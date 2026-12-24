#include "ev3/ui.hpp"
#include "ev3/fastio.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <dirent.h>
#include <linux/input.h>
#include <mutex>
#include <string>
#include <sys/ioctl.h>
#include <thread>

namespace ev3 {

using fastio::FileDescriptor;

// ---------------------------------------------------------------- lights

namespace {
constexpr const char* kLeds[4] = {
    "/sys/class/leds/led0:red:brick-status/", "/sys/class/leds/led0:green:brick-status/",
    "/sys/class/leds/led1:red:brick-status/", "/sys/class/leds/led1:green:brick-status/"};
}

void Leds::set(LedColor left, LedColor right) {
    static const auto files = [] {
        std::array<FileDescriptor, 4> out;
        for (size_t i = 0; i < out.size(); ++i) out[i].open((std::string(kLeds[i]) + "brightness").c_str(), O_WRONLY);
        return out;
    }();
    const LedColor colors[2] = {left, right};
    for (size_t i = 0; i < files.size(); ++i) {
        const LedColor c = colors[i / 2];
        const bool on = c == LedColor::Orange || c == (i % 2 == 0 ? LedColor::Red : LedColor::Green);
        files[i].write_str(on ? "255" : "0");
    }
}

void Leds::set_trigger(std::string_view name) {
    for (const char* led : kLeds) FileDescriptor((std::string(led) + "trigger").c_str(), O_WRONLY).write_str(name);
}

// ---------------------------------------------------------------- buttons

namespace {

constexpr std::array<int, 6> kKeys = {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER, KEY_BACKSPACE};
using KeyBits = std::array<uint8_t, KEY_MAX / 8 + 1>;
bool has_key(const KeyBits& bits, int key) { return bits[static_cast<size_t>(key / 8)] >> (key % 8) & 1; }

FileDescriptor open_buttons() {
    FileDescriptor found;
    if (DIR* dir = ::opendir("/dev/input")) {
        while (const dirent* e = ::readdir(dir)) {
            if (!std::string_view(e->d_name).starts_with("event")) continue;
            FileDescriptor fd((std::string("/dev/input/") + e->d_name).c_str(), O_RDONLY);
            KeyBits keys{};
            if (fd.is_open() && ::ioctl(fd.get(), EVIOCGBIT(EV_KEY, sizeof(keys)), keys.data()) >= 0 &&
                has_key(keys, KEY_ENTER) && has_key(keys, KEY_UP)) {
                found = std::move(fd);
                break;
            }
        }
        ::closedir(dir);
    }
    return found;
}

// Reads the buttons in a thread, so short presses are not missed while the program works.
class Pad {
public:
    struct Event {
        Button button;
        bool pressed;
    };

    // Never destroyed: other threads may wait here when the program ends.
    static Pad& instance() {
        static Pad& pad = *new Pad;
        return pad;
    }

    unsigned mask() const { return mask_.load(); }
    unsigned total() {
        std::lock_guard lock(mutex_);
        return total_;
    }

    // Next event from the number "at" that matches, at moves behind it.
    template <typename F>
    std::optional<Event> next(unsigned& at, int32_t timeout_ms, F matches) {
        std::optional<Event> found;
        const auto ready = [&] {
            if (total_ - at > events_.size()) at = total_ - events_.size(); // too slow
            while (!found && at != total_)
                if (const Event& e = events_[at++ % events_.size()]; matches(e)) found = e;
            return found.has_value();
        };
        std::unique_lock lock(mutex_);
        if (timeout_ms > 0) changed_.wait_for(lock, Milliseconds(timeout_ms), ready);
        else changed_.wait(lock, ready);
        return found;
    }

private:
    Pad() : file_(open_buttons()) {
        if (!file_.is_open()) return;
        synchronize();
        std::thread(&Pad::read, this).detach();
    }

    void add(size_t button, bool pressed) {
        const unsigned bit = 1u << button;
        if (((mask_ & bit) != 0) == pressed) return; // repeated by the kernel
        mask_ ^= bit;
        {
            std::lock_guard lock(mutex_);
            events_[total_++ % events_.size()] = {static_cast<Button>(button), pressed};
        }
        changed_.notify_all();
    }

    // At the beginning and after events were lost
    void synchronize() {
        KeyBits keys{};
        if (::ioctl(file_.get(), EVIOCGKEY(sizeof(keys)), keys.data()) < 0) return;
        for (size_t i = 0; i < kKeys.size(); ++i) add(i, has_key(keys, kKeys[i]));
    }

    void read() {
        input_event e;
        for (ssize_t n; (n = ::read(file_.get(), &e, sizeof(e))) == sizeof(e) || (n < 0 && errno == EINTR);) {
            if (n < 0) continue;
            if (e.type == EV_SYN && e.code == SYN_DROPPED) synchronize();
            if (e.type != EV_KEY) continue;
            const auto key = std::find(kKeys.begin(), kKeys.end(), e.code);
            if (key != kKeys.end()) add(static_cast<size_t>(key - kKeys.begin()), e.value != 0);
        }
    }

    FileDescriptor file_;
    std::atomic<unsigned> mask_{0};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::array<Event, 32> events_{};
    unsigned total_{0};
};

} // namespace

unsigned Buttons::mask() { return Pad::instance().mask(); }

std::vector<Button> Buttons::pressed() {
    std::vector<Button> all;
    for (unsigned m = mask(), i = 0; m >> i; ++i)
        if (m >> i & 1) all.push_back(static_cast<Button>(i));
    return all;
}

std::optional<Button> Buttons::wait(int32_t timeout_ms) {
    Pad& pad = Pad::instance();
    unsigned at = pad.total();
    const auto event = pad.next(at, timeout_ms, [](const Pad::Event& e) { return e.pressed; });
    return event ? std::optional(event->button) : std::nullopt;
}

std::optional<Button> Buttons::wait_event(bool& pressed, int32_t timeout_ms) {
    Pad& pad = Pad::instance();
    static thread_local unsigned at = pad.total();
    const auto event = pad.next(at, timeout_ms, [](const Pad::Event&) { return true; });
    if (!event) return std::nullopt;
    pressed = event->pressed;
    return event->button;
}

void Buttons::on_event(std::function<void(Button, bool)> callback) {
    std::thread([at = Pad::instance().total(), callback = std::move(callback)]() mutable {
        while (const auto e = Pad::instance().next(at, 0, [](const Pad::Event&) { return true; }))
            callback(e->button, e->pressed);
    }).detach();
}

// ---------------------------------------------------------------- battery, board

namespace {

constexpr const char* kBattery = "/sys/class/power_supply/lego-ev3-battery/";

int32_t thousandth(const FileDescriptor& file) {
    int32_t v = 0;
    return file.read_int(v) ? v / 1000 : 0;
}

std::string read_first(std::initializer_list<const char*> paths) {
    char text[64] = "";
    for (const char* path : paths)
        if (FileDescriptor(path, O_RDONLY).read_str(text, sizeof(text)) > 0) break;
    return text;
}

} // namespace

int32_t Battery::voltage_mv() {
    static const FileDescriptor file((std::string(kBattery) + "voltage_now").c_str(), O_RDONLY);
    return thousandth(file);
}

int32_t Battery::current_ma() {
    static const FileDescriptor file((std::string(kBattery) + "current_now").c_str(), O_RDONLY);
    return thousandth(file);
}

bool Battery::is_rechargeable() {
    static const bool yes = read_first({(std::string(kBattery) + "technology").c_str()}) == "Li-ion";
    return yes; // the battery cannot be changed while the brick is on
}

int32_t Battery::percentage() {
    const int32_t empty = is_rechargeable() ? 7000 : 6000, full = is_rechargeable() ? 8200 : 9000;
    return std::clamp((voltage_mv() - empty) * 100 / (full - empty), 0, 100);
}

std::string Board::model() { return read_first({"/sys/devices/soc0/machine", "/sys/firmware/devicetree/base/model"}); }
std::string Board::hw_rev() { return read_first({"/sys/devices/soc0/soc_id", "/sys/devices/platform/board/hw_rev"}); }
std::string Board::serial_num() {
    return read_first({"/sys/class/bluetooth/hci0/address", "/sys/devices/platform/board/serial_num"});
}

} // namespace ev3
