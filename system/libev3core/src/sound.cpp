#include "ev3/sound.hpp"
#include "ev3/types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <memory>
#include <mutex>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

// Talks to the kernel directly: loading libasound takes a third of a second on the
// brick and aplay would be another process for every sound.

namespace ev3 {

namespace {

constexpr const char* kPcmDevice = "/dev/snd/pcmC0D0p";
constexpr const char* kControlDevice = "/dev/snd/controlC0";
constexpr int kMaxVolume = 256;          // of both mixer controls
constexpr uint32_t kMinRate = 8000;      // of the driver, which has only 16-bit mono
constexpr uint32_t kMaxRate = 22050;
constexpr unsigned kPeriodFrames = 2048; // the smallest period of the driver
constexpr unsigned kPeriods = 4;

// ---------------------------------------------------------------- volume

constexpr const char* kBeepVolume = "Beep Playback Volume";
constexpr const char* kFileVolume = "PCM Playback Volume";

int control_fd() {
    static const int fd = ::open(kControlDevice, O_RDWR | O_CLOEXEC);
    return fd;
}

bool control(const char* name, unsigned long request, long& value) {
    snd_ctl_elem_value v{};
    v.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
    std::strncpy(reinterpret_cast<char*>(v.id.name), name, sizeof(v.id.name) - 1);
    v.value.integer.value[0] = value;
    if (::ioctl(control_fd(), request, &v) < 0) return false;
    value = v.value.integer.value[0];
    return true;
}

void set_control(const char* name, int32_t percent) {
    long raw = (std::clamp(percent, 0, 100) * kMaxVolume + 50) / 100;
    control(name, SNDRV_CTL_IOCTL_ELEM_WRITE, raw);
}

// ---------------------------------------------------------------- beeper

int beeper_fd() {
    static const int fd = [] {
        if (const int f = ::open("/dev/input/by-path/platform-sound-event", O_WRONLY | O_CLOEXEC); f >= 0) return f;
        int found = -1;
        if (DIR* dir = ::opendir("/dev/input")) {
            while (const dirent* e = ::readdir(dir)) {
                if (std::strncmp(e->d_name, "event", 5) != 0) continue;
                const std::string path = std::string("/dev/input/") + e->d_name;
                const int f = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
                unsigned long events = 0;
                if (f >= 0 && ::ioctl(f, EVIOCGBIT(0, sizeof(events)), &events) >= 0 && (events >> EV_SND & 1)) {
                    found = f;
                    break;
                }
                if (f >= 0) ::close(f);
            }
            ::closedir(dir);
        }
        return found;
    }();
    return fd;
}

void tone(int32_t hz) {
    input_event event{};
    event.type = EV_SND;
    event.code = SND_TONE;
    event.value = hz;
    (void)!::write(beeper_fd(), &event, sizeof(event));
}

// ---------------------------------------------------------------- files

uint32_t le(const uint8_t* p, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(p[i]) << (8 * i);
    return v;
}

// Reads a file as 16-bit mono samples with a rate that the driver accepts.
class SoundFile {
public:
    SoundFile() = default;
    SoundFile(const SoundFile&) = delete;
    ~SoundFile() { if (file_) std::fclose(file_); }

    // Returns an error message, empty on success.
    std::string open(const std::string& path) {
        file_ = std::fopen(path.c_str(), "rbe");
        if (!file_) return "cannot open " + path + ": " + std::strerror(errno);
        uint8_t h[12];
        if (std::fread(h, 1, 8, file_) != 8) return "the file is empty";
        std::string error;
        if (std::memcmp(h, "RIFF", 4) == 0) error = parse_wav();
        else if (h[0] == 1 && h[1] == 0) parse_rsf(h);
        else if (h[0] == 1 && h[1] == 1) error = "compressed RSF files are not supported";
        else error = "not a WAV or RSF file";
        if (!error.empty()) return error;

        out_rate_ = std::clamp(rate_, kMinRate, kMaxRate);
        step_ = static_cast<uint32_t>((static_cast<uint64_t>(rate_) << 16) / out_rate_);
        raw_.resize(static_cast<size_t>(frame_bytes_) * 1024);
        return {};
    }

    uint32_t rate() const { return out_rate_; }

    // Fills the buffer, returns the number of samples. 0 is the end.
    size_t read(int16_t* out, size_t count) {
        size_t n = 0;
        if (rate_ == out_rate_) {
            int32_t s;
            while (n < count && next(s)) out[n++] = static_cast<int16_t>(s);
            return n;
        }
        // Linear interpolation. When the rate goes down, the samples in between are
        // averaged, which also removes most of the aliasing.
        if (!primed_) {
            primed_ = next(a_);
            if (!primed_) return 0;
            b_ = a_;
            (void)next(b_);
        }
        while (n < count && !finished_) {
            out[n++] = static_cast<int16_t>(a_ + (((b_ - a_) * static_cast<int32_t>(position_ >> 1)) >> 15));
            position_ += step_;
            const uint32_t skip = position_ >> 16;
            position_ &= 0xFFFF;
            int32_t sum = 0;
            uint32_t got = 0;
            for (; got < skip; ++got) {
                int32_t s;
                if (!next(s)) { finished_ = true; break; }
                sum += s;
            }
            if (got) {
                a_ = b_;
                b_ = sum / static_cast<int32_t>(got);
            }
        }
        return n;
    }

private:
    std::string parse_wav() {
        uint8_t h[40];
        if (std::fread(h, 1, 4, file_) != 4 || std::memcmp(h, "WAVE", 4) != 0) return "not a WAV file";
        bool have_format = false;
        while (std::fread(h, 1, 8, file_) == 8) {
            const uint32_t size = le(h + 4, 4);
            if (std::memcmp(h, "data", 4) == 0) {
                if (!have_format) return "damaged WAV file";
                // programs that record to a pipe write 0 or 0xFFFFFFFF
                left_ = size == 0 ? UINT32_MAX : size;
                return {};
            }
            uint32_t rest = size + (size & 1);
            if (std::memcmp(h, "fmt ", 4) == 0) {
                const uint32_t n = std::min<uint32_t>(size, sizeof(h));
                if (n < 16 || std::fread(h, 1, n, file_) != n) return "damaged WAV file";
                rest -= n;
                uint32_t format = le(h, 2);
                if (format == 0xFFFE && n >= 26) format = le(h + 24, 2);
                channels_ = le(h + 2, 2);
                rate_ = le(h + 4, 4);
                bytes_ = static_cast<int>(le(h + 14, 2) + 7) / 8;
                is_float_ = format == 3;
                if ((format != 1 && format != 3) || (is_float_ && bytes_ != 4))
                    return "compressed WAV files are not supported, save it as PCM";
                if (bytes_ < 1 || bytes_ > 4 || channels_ < 1 || channels_ > 8 || rate_ < 1000 || rate_ > 192000)
                    return "unknown WAV format";
                frame_bytes_ = static_cast<uint32_t>(bytes_) * channels_;
                have_format = true;
            }
            // not every file is seekable, but the ones on a disk are
            if (std::fseek(file_, static_cast<long>(rest), SEEK_CUR) != 0) return "damaged WAV file";
        }
        return "the WAV file has no sound";
    }

    // LEGO: big endian, format, number of bytes, rate, repeat
    void parse_rsf(const uint8_t* h) {
        left_ = static_cast<uint32_t>(h[2] << 8 | h[3]);
        rate_ = static_cast<uint32_t>(h[4] << 8 | h[5]);
        if (rate_ < 1000) rate_ = 8000;
        bytes_ = 1;
        channels_ = frame_bytes_ = 1;
    }

    bool next(int32_t& sample) {
        if (at_ == size_) {
            const size_t want = std::min<size_t>(raw_.size(), left_ - left_ % frame_bytes_);
            size_ = want ? std::fread(raw_.data(), 1, want, file_) : 0;
            size_ -= size_ % frame_bytes_;
            left_ -= static_cast<uint32_t>(size_);
            at_ = 0;
            if (size_ == 0) return false;
        }
        int32_t sum = 0;
        for (uint32_t c = 0; c < channels_; ++c, at_ += static_cast<size_t>(bytes_)) {
            const uint8_t* p = raw_.data() + at_;
            if (is_float_) {
                float f;
                std::memcpy(&f, p, 4);
                sum += static_cast<int32_t>(std::clamp(f, -1.0f, 1.0f) * 32767.0f);
            } else if (bytes_ == 1) {
                sum += (p[0] - 128) * 256;
            } else {
                sum += static_cast<int16_t>(p[bytes_ - 2] | p[bytes_ - 1] << 8); // the upper 16 bits
            }
        }
        sample = channels_ == 1 ? sum : sum / static_cast<int32_t>(channels_);
        return true;
    }

    FILE* file_{nullptr};
    uint32_t rate_{0}, out_rate_{0}, channels_{1}, frame_bytes_{1}, left_{0};
    int bytes_{2};
    bool is_float_{false};
    std::vector<uint8_t> raw_;
    size_t at_{0}, size_{0};
    uint32_t step_{0}, position_{0};
    int32_t a_{0}, b_{0};
    bool primed_{false}, finished_{false};
};

// ---------------------------------------------------------------- PCM device

void set_mask(snd_pcm_hw_params& p, int n, unsigned bit) {
    auto& m = p.masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];
    std::memset(&m, 0, sizeof(m));
    m.bits[bit >> 5] = 1u << (bit & 31);
}

void set_interval(snd_pcm_hw_params& p, int n, unsigned value) {
    auto& i = p.intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
    i = {};
    i.min = i.max = value;
    i.integer = 1;
}

bool configure(int fd, uint32_t rate) {
    snd_pcm_hw_params hw{};
    std::memset(hw.masks, 0xFF, sizeof(hw.masks));
    for (auto& i : hw.intervals) i.max = UINT32_MAX;
    hw.rmask = UINT32_MAX;
    hw.info = UINT32_MAX;
    set_mask(hw, SNDRV_PCM_HW_PARAM_ACCESS, static_cast<unsigned>(SNDRV_PCM_ACCESS_RW_INTERLEAVED));
    set_mask(hw, SNDRV_PCM_HW_PARAM_FORMAT, static_cast<unsigned>(SNDRV_PCM_FORMAT_S16_LE));
    set_mask(hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, static_cast<unsigned>(SNDRV_PCM_SUBFORMAT_STD));
    set_interval(hw, SNDRV_PCM_HW_PARAM_CHANNELS, 1);
    set_interval(hw, SNDRV_PCM_HW_PARAM_RATE, rate);
    set_interval(hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, kPeriodFrames);
    set_interval(hw, SNDRV_PCM_HW_PARAM_PERIODS, kPeriods);
    if (::ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) < 0) return false;

    const snd_pcm_uframes_t buffer = kPeriodFrames * kPeriods;
    snd_pcm_sw_params sw{};
    sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
    sw.period_step = 1;
    sw.avail_min = kPeriodFrames;
    sw.start_threshold = buffer / 2;
    sw.stop_threshold = buffer;
    sw.boundary = buffer;
    while (sw.boundary * 2 <= 0x7FFFFFFFul - buffer) sw.boundary *= 2;
    return ::ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) == 0 && ::ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) == 0;
}

// ---------------------------------------------------------------- player

struct Session {
    std::unique_ptr<SoundFile> file; // null for a tone
    int32_t frequency{0}, volume{-1};
    Milliseconds duration{0};
    bool stopped{false}, done{false}, ok{false};
    int pcm{-1};
};

struct Player {
    std::mutex mutex;
    std::condition_variable changed;
    std::shared_ptr<Session> current;
    std::string error;
};

// Never destroyed: a background sound may still run when the program exits.
Player& player() {
    static Player& p = *new Player;
    return p;
}

std::string play_samples(Session& s) {
    Player& p = player();
    int fd = -1;
    // The previous sound, perhaps of another program, may need a moment to end.
    for (int i = 0; i < 20; ++i) {
        fd = ::open(kPcmDevice, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0 || (errno != EBUSY && errno != EAGAIN)) break;
        std::this_thread::sleep_for(Milliseconds(25));
    }
    if (fd < 0)
        return errno == EBUSY || errno == EAGAIN ? "the speaker is used by another program" : "no sound device";
    ::fcntl(fd, F_SETFL, 0); // writes shall wait
    tone(0);                 // a tone would block the device
    if (!configure(fd, s.file->rate())) {
        ::close(fd);
        return std::string("cannot set the sound device: ") + std::strerror(errno);
    }
    {
        std::lock_guard lock(p.mutex);
        s.pcm = fd;
    }
    auto stopped = [&] {
        std::lock_guard lock(p.mutex);
        return s.stopped;
    };

    std::string error;
    std::array<int16_t, kPeriodFrames> samples;
    while (error.empty() && !stopped()) {
        const size_t n = s.file->read(samples.data(), samples.size());
        if (n == 0) break;
        size_t done = 0;
        for (int failures = 0; done < n && !stopped();) {
            snd_xferi x{};
            x.buf = samples.data() + done;
            x.frames = n - done;
            if (::ioctl(fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) == 0) {
                done += static_cast<size_t>(x.result);
                failures = 0;
            } else if (errno == EINTR) {
                continue;
            } else if (++failures > 5) {
                error = std::string("cannot play: ") + std::strerror(errno);
                break;
            } else {
                // underrun, or a tone of another program has just started
                if (errno == EBUSY) std::this_thread::sleep_for(Milliseconds(20));
                ::ioctl(fd, SNDRV_PCM_IOCTL_PREPARE);
            }
        }
    }
    if (error.empty() && !stopped())
        while (::ioctl(fd, SNDRV_PCM_IOCTL_DRAIN) < 0 && errno == EINTR) {}
    std::lock_guard lock(p.mutex);
    s.pcm = -1;
    ::close(fd);
    return error;
}

void run(const std::shared_ptr<Session>& s) {
    Player& p = player();
    std::string error;
    if (s->file) {
        error = play_samples(*s);
    } else {
        // the volume from the settings comes back after the tone
        long before = 0;
        const bool change = s->volume >= 0 && control(kBeepVolume, SNDRV_CTL_IOCTL_ELEM_READ, before);
        if (change) set_control(kBeepVolume, s->volume);
        tone(s->frequency);
        {
            std::unique_lock lock(p.mutex);
            p.changed.wait_for(lock, s->duration, [&] { return s->stopped; });
        }
        tone(0);
        if (change) control(kBeepVolume, SNDRV_CTL_IOCTL_ELEM_WRITE, before);
    }
    std::lock_guard lock(p.mutex);
    s->done = true;
    s->ok = error.empty() && !s->stopped;
    if (p.current == s) p.error = error;
    p.changed.notify_all();
}

// Replaces the current sound.
void begin(const std::shared_ptr<Session>& s) {
    Sound::stop();
    Player& p = player();
    std::lock_guard lock(p.mutex);
    p.current = s;
    p.error.clear();
}

std::shared_ptr<Session> open_file(std::string_view path) {
    auto s = std::make_shared<Session>();
    s->file = std::make_unique<SoundFile>();
    if (const std::string error = s->file->open(std::string(path)); !error.empty()) {
        Player& p = player();
        std::lock_guard lock(p.mutex);
        p.error = error;
        return nullptr;
    }
    begin(s);
    return s;
}

std::shared_ptr<Session> make_tone(int32_t hz, Milliseconds duration, int32_t volume) {
    if (duration.count() <= 0) return nullptr;
    auto s = std::make_shared<Session>();
    s->frequency = std::max(hz, 0);
    s->volume = volume;
    s->duration = duration;
    begin(s);
    return s;
}

} // namespace

// ---------------------------------------------------------------- public API

void Sound::set_volume(int32_t percent) {
    set_control(kBeepVolume, percent);
    set_control(kFileVolume, percent);
}

int32_t Sound::volume() {
    long raw = kMaxVolume;
    control(kFileVolume, SNDRV_CTL_IOCTL_ELEM_READ, raw);
    return static_cast<int32_t>((raw * 100 + kMaxVolume / 2) / kMaxVolume);
}

void Sound::play_tone(int32_t frequency_hz, int32_t time_ms, int32_t volume, bool wait) {
    const auto s = make_tone(frequency_hz, Milliseconds(time_ms), volume);
    if (!s) return;
    if (wait) run(s);
    else std::thread(run, s).detach();
}

void Sound::beep(int count) {
    for (int i = 0; i < count; ++i) {
        if (i > 0) std::this_thread::sleep_for(Milliseconds(50));
        play_tone(440, 100);
    }
}

bool Sound::play_file(std::string_view path, bool wait) {
    const auto s = open_file(path);
    if (!s) return false;
    if (!wait) {
        std::thread(run, s).detach();
        return true;
    }
    run(s);
    return s->ok;
}

bool Sound::is_playing() {
    Player& p = player();
    std::lock_guard lock(p.mutex);
    return p.current && !p.current->done;
}

bool Sound::wait(int32_t timeout_ms) {
    Player& p = player();
    std::unique_lock lock(p.mutex);
    const auto s = p.current;
    const auto done = [&] { return !s || s->done; };
    if (timeout_ms > 0) return p.changed.wait_for(lock, Milliseconds(timeout_ms), done);
    p.changed.wait(lock, done);
    return true;
}

void Sound::stop() {
    Player& p = player();
    std::unique_lock lock(p.mutex);
    const auto s = p.current;
    if (!s || s->done) {
        tone(0); // a program that was killed leaves its tone on
        return;
    }
    s->stopped = true;
    if (s->pcm >= 0) ::ioctl(s->pcm, SNDRV_PCM_IOCTL_DROP); // wakes a waiting write
    p.changed.notify_all();
    p.changed.wait_for(lock, Milliseconds(1000), [&] { return s->done; });
}

std::string Sound::last_error() {
    Player& p = player();
    std::lock_guard lock(p.mutex);
    return p.error;
}

} // namespace ev3
