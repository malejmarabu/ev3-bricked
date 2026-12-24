// ev3link: upload, run and watch programs from a computer. See README.md for the protocol.
//
// A computer that comes over the USB cable or paired Bluetooth gets a key. Over Wi-Fi only
// a computer that has a key can connect. Every frame is signed.
#include "launch.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdlib>
#include <dirent.h>
#include <ev3/ev3.hpp>
#include <fcntl.h>
#include <filesystem>
#include <linux/input.h>
#include <map>
#include <net/if.h>
#include <netinet/tcp.h>
#include <optional>
#include <poll.h>
#include <pty.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <utility>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Ms = std::chrono::milliseconds;

namespace {

constexpr size_t kMaxFrame = 16384;
constexpr size_t kHead = 5, kTag = 8;
constexpr size_t kFull = 32768;   // a slow connection does not collect more output than this
constexpr size_t kRecent = 65536; // output that waits for a computer that has lost its connection
constexpr Ms kStalled{2000};      // a connection that takes nothing for so long does not slow the program down
constexpr int kPort = 3017;       // needs a key
constexpr int kTrustedPort = 3018; // only on the bridge of USB and Bluetooth
constexpr size_t kMaxClients = 8, kMaxStrangers = 4;

std::string env(const char* name, const char* other) {
    const char* v = std::getenv(name);
    return v ? v : other;
}
const std::string kRun = env("EV3LINK_RUN", "/run/ev3");
const std::string kKeys = env("EV3LINK_KEYS", "/etc/ev3link.keys");
const std::string kHome = env("EV3LINK_HOME", "/home/root/bricked/programs");
const std::string kTrustedInterface = env("EV3LINK_INTERFACE", "br0");

[[gnu::format(printf, 1, 2)]] void log(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::fputs("ev3link: ", stderr);
    std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
    va_end(args);
}

// ---------------------------------------------------------------- text

std::string escape(std::string_view text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : text) {
        if (c <= 0x20 || c == 0x7F || c == '%') { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
        else out += static_cast<char>(c);
    }
    return out;
}

int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

std::string unescape(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0) {
            out += static_cast<char>(digit(text[i + 1]) << 4 | digit(text[i + 2]));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

std::string to_hex(std::string_view data) {
    std::string out;
    for (const unsigned char c : data) { out += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15]; }
    return out;
}

std::string from_hex(std::string_view text) {
    std::string out;
    for (size_t i = 0; i + 1 < text.size(); i += 2) {
        if (digit(text[i]) < 0 || digit(text[i + 1]) < 0) return {};
        out += static_cast<char>(digit(text[i]) << 4 | digit(text[i + 1]));
    }
    return out;
}

std::vector<std::string> split(std::string_view text, char by) {
    std::vector<std::string> out;
    for (size_t at = 0;;) {
        const auto end = text.find(by, at);
        out.push_back(unescape(text.substr(at, end - at)));
        if (end == std::string_view::npos) return out;
        at = end + 1;
    }
}

std::string json(std::string_view text) {
    std::string out = "\"";
    for (const unsigned char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (c >= 0x20) out += static_cast<char>(c);
    }
    return out + '"';
}

std::string random_bytes(size_t n) {
    std::string out(n, '\0');
    for (size_t done = 0; done < n;)
        if (const ssize_t r = getrandom(out.data() + done, n - done, 0); r > 0) done += static_cast<size_t>(r);
    return out;
}

std::string first_line(const std::string& path) {
    std::ifstream in(path);
    std::string line;
    std::getline(in, line);
    return line;
}

void clean_child() {
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, nullptr);
    signal(SIGPIPE, SIG_DFL);
}

void nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

std::string serial_number() {
    static const std::string serial = [] {
        std::string s = env("EV3LINK_SERIAL", ev3::Board::serial_num().c_str());
        if (s.empty()) s = first_line("/etc/machine-id").substr(0, 12);
        return s.empty() ? std::string("000000000000") : s;
    }();
    return serial;
}

std::string brick_name() { return first_line(env("EV3LINK_HOSTNAME", "/etc/hostname")); }

// ---------------------------------------------------------------- keys of computers

// "<id> <key> <name>" lines
struct Computer { std::string key, name; };

std::map<std::string, Computer> load_keys() {
    std::map<std::string, Computer> out;
    std::ifstream in(kKeys);
    for (std::string line; std::getline(in, line);) {
        const auto words = split(line, ' ');
        if (words.size() == 3 && words[1].size() == 64) out[words[0]] = {from_hex(words[1]), words[2]};
    }
    return out;
}

void save_keys(const std::map<std::string, Computer>& all) {
    const std::string part = kKeys + ".new";
    const int fd = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return log("cannot save the keys: %s", std::strerror(errno));
    std::string text;
    for (const auto& [id, c] : all) text += escape(id) + ' ' + to_hex(c.key) + ' ' + escape(c.name) + '\n';
    const bool ok = write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()) && fsync(fd) == 0;
    close(fd);
    if (ok) rename(part.c_str(), kKeys.c_str());
}

// ---------------------------------------------------------------- state of the brick

std::vector<ev3::Motor>& all_motors() {
    static std::vector<ev3::Motor> motors = [] {
        std::vector<ev3::Motor> all;
        for (int p = 0; p < 4; ++p) all.emplace_back(static_cast<ev3::Port>(static_cast<int>(ev3::Port::A) + p));
        return all;
    }();
    return motors;
}

std::string state_json(const std::string& program) {
    auto& motors = all_motors();
    static std::vector<ev3::Sensor> sensors = [] {
        std::vector<ev3::Sensor> all;
        for (int p = 0; p < 4; ++p) all.emplace_back(static_cast<ev3::Port>(static_cast<int>(ev3::Port::S1) + p), Ms(0));
        return all;
    }();
    std::string out = "{\"program\":" + json(program) + ",\"battery\":{\"mv\":" + std::to_string(ev3::Battery::voltage_mv()) +
                      ",\"percent\":" + std::to_string(ev3::Battery::percentage()) + "},\"motors\":[";
    for (size_t i = 0; i < motors.size(); ++i) {
        const auto& m = motors[i];
        out += (i ? ",{\"port\":\"" : "{\"port\":\"") + std::string(1, static_cast<char>('A' + i)) + '"';
        if (m.is_connected())
            out += ",\"name\":" + json(m.name()) + ",\"position\":" + std::to_string(m.position()) + ",\"speed\":" + std::to_string(m.speed()) +
                   ",\"stalled\":" + (m.is_stalled() ? "true" : "false");
        out += '}';
    }
    out += "],\"sensors\":[";
    for (size_t i = 0; i < sensors.size(); ++i) {
        const auto& s = sensors[i];
        out += (i ? ",{\"port\":\"" : "{\"port\":\"") + std::to_string(i + 1) + '"';
        if (s.is_connected()) {
            out += ",\"name\":" + json(s.name()) + ",\"mode\":" + json(s.mode()) + ",\"units\":" + json(s.units()) + ",\"values\":[";
            const auto values = s.values();
            for (size_t v = 0; v < values.size(); ++v) out += (v ? "," : "") + std::to_string(values[v]);
            out += ']';
        }
        out += '}';
    }
    return out + "]}";
}

// Motors that are driven from a phone. Every frame has the whole state, so only the last one matters.
class Drive {
public:
    enum Mode : uint8_t { Coast, Brake, Hold, Power, Speed, Position, Free = 255 };
    static constexpr size_t kMotors = 4, kSize = 2 + 4 * kMotors;

    // A frame waits here until all that have come are read.
    bool take(std::string_view frame) {
        if (frame.size() != kSize) return false;
        frame.copy(next_.data(), kSize);
        fresh_ = true;
        return true;
    }
    bool fresh() const { return fresh_; }

    void apply() {
        fresh_ = stopped_ = false;
        heard_ = Clock::now();
        for (size_t i = 0; i < kMotors; ++i) {
            const auto at = [&](size_t n) { return static_cast<uint8_t>(next_[2 + 4 * i + n]); };
            Target t{at(0), static_cast<int16_t>(at(1) << 8 | at(2)), at(3)};
            if (t == now_[i]) continue;
            // A motor that is plugged in later gets it with the next frame.
            now_[i] = command(i, t) ? t : Target{};
        }
    }

    // Nothing has come for too long: the wheels stop, a steering keeps its position.
    Clock::time_point limit() const { return stopped_ ? Clock::time_point::max() : heard_ + timeout_; }
    void stop(ev3::Stop how) {
        if (stopped_) return;
        stopped_ = true;
        for (size_t i = 0; i < kMotors; ++i) {
            if (now_[i].mode == Power || now_[i].mode == Speed) all_motors()[i].stop(how);
            if (now_[i].mode != Position) now_[i] = {};
        }
    }
    void end() {
        stop(ev3::Stop::Brake);
        for (size_t i = 0; i < kMotors; ++i)
            if (now_[i].mode == Position || now_[i].mode == Hold) all_motors()[i].stop(ev3::Stop::Coast);
        now_ = {};
    }
    // A program has reset the motors.
    void forget() { now_ = {}; zero_ = {}; }

    void start(Ms timeout) { *this = Drive(zero_); timeout_ = timeout; heard_ = Clock::now(); }
    void set_zero(size_t motor, int32_t position) { zero_[motor] = all_motors()[motor].position() - position; now_[motor] = {}; }

    // "<number of the last frame>", with values also the motors: connected, position, speed
    std::string answer(bool values) const {
        std::string out(next_.data(), 2);
        if (!values) return out;
        const auto add = [&](uint32_t v, int bytes) { while (bytes--) out += static_cast<char>(v >> (8 * bytes)); };
        for (size_t i = 0; i < kMotors; ++i) {
            const auto& m = all_motors()[i];
            const bool there = m.is_connected();
            add(there ? 1 + 2 * m.is_stalled() : 0, 1);
            add(there ? static_cast<uint32_t>(m.position() - zero_[i].value_or(0)) : 0, 4);
            add(there ? static_cast<uint32_t>(m.speed()) : 0, 2);
        }
        return out;
    }

    Drive() = default;

private:
    struct Target {
        uint8_t mode{Free};
        int16_t value{0};
        uint8_t extra{0}; // speed: time to the full speed in 10 ms, position: speed in %
        bool operator==(const Target&) const = default;
    };
    using Zero = std::array<std::optional<int32_t>, kMotors>;
    explicit Drive(const Zero& zero) : zero_(zero) {}

    bool command(size_t i, const Target& t) {
        auto& m = all_motors()[i];
        switch (t.mode) {
        case Coast: return m.stop(ev3::Stop::Coast);
        case Brake: return m.stop(ev3::Stop::Brake);
        case Hold: return m.stop(ev3::Stop::Hold);
        case Power: return m.run_direct(t.value / 10);
        case Speed: {
            const int32_t ramp = std::max(1, t.extra * 10); // 0 would be half a second
            if (now_[i].mode != Speed || now_[i].extra != t.extra) m.set_ramp(ramp, ramp);
            return m.run(m.max_speed() * t.value / 1000);
        }
        case Position: {
            if (now_[i].mode != Position) m.set_ramp(100, 100);
            if (!zero_[i]) {
                const int32_t here = m.position();
                if (!m.is_connected()) return false;
                zero_[i] = here;
            }
            return m.run_target(*zero_[i] + t.value, m.max_speed() * std::clamp<int>(t.extra, 1, 100) / 100, ev3::Stop::Hold, false);
        }
        default: return true; // Free: a program or a single movement has it
        }
    }

    std::array<char, kSize> next_{};
    std::array<Target, kMotors> now_{};
    Zero zero_{}; // the middle of a steering
    Clock::time_point heard_{};
    Ms timeout_{500};
    bool fresh_{false}, stopped_{true};
};

// While somebody drives, nothing else may take the processor.
void hurry(bool on) {
    static std::string before;
    static const std::string governor = "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor";
    sched_param p{};
    p.sched_priority = on ? 1 : 0;
    sched_setscheduler(0, on ? SCHED_RR | SCHED_RESET_ON_FORK : SCHED_OTHER, &p);
    if (on) before = first_line(governor);
    if (on || !before.empty()) std::ofstream(governor) << (on ? "performance" : before) << '\n';
}

// What a program could leave behind
void reset_hardware() {
    ev3::Sound::stop();
    for (const ev3::Port p : {ev3::Port::A, ev3::Port::B, ev3::Port::C, ev3::Port::D}) ev3::Motor(p).reset();
    std::error_code ec;
    for (const auto& e : fs::directory_iterator("/sys/class/lego-port", ec)) {
        if (first_line(e.path() / "address").find(":in") == std::string::npos || first_line(e.path() / "mode") == "auto") continue;
        std::ofstream(e.path() / "mode") << "auto\n";
    }
}

// The picture on the display: 1 bit for a pixel, 1 is black, 23 bytes for a line
std::string screen() {
    constexpr int w = 178, h = 128;
    std::string fb(w * h * 4, '\0'), out(23 * h, '\0');
    const int fd = open(env("EV3LINK_FB", "/dev/fb0").c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    const ssize_t n = pread(fd, fb.data(), fb.size(), 0);
    close(fd);
    if (n != static_cast<ssize_t>(fb.size())) return {};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (static_cast<unsigned char>(fb[static_cast<size_t>(4 * (y * w + x) + 1)]) < 128)
                out[static_cast<size_t>(23 * y + x / 8)] |= static_cast<char>(0x80 >> (x % 8));
    return out;
}

bool press(int code, bool down) {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator("/dev/input", ec)) {
        if (!e.path().filename().string().starts_with("event")) continue;
        const int fd = open(e.path().c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned char keys[KEY_MAX / 8 + 1] = {};
        bool ok = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) >= 0 && (keys[code / 8] >> (code % 8) & 1);
        if (ok) {
            input_event ev[2] = {};
            ev[0].type = EV_KEY; ev[0].code = static_cast<__u16>(code); ev[0].value = down;
            ok = write(fd, ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev));
        }
        close(fd);
        if (ok) return true;
    }
    return false;
}

// ---------------------------------------------------------------- connections

struct Stream {
    enum Kind { Put, Get, Process, Watch, Mirror, Socket, Drive } kind;
    explicit Stream(Kind k) : kind(k) {}
    int fd{-1};        // the file, or output of the process
    pid_t pid{-1};
    bool terminal{false}, program{false};
    std::string part, path; // Put
    int mode{0644};
    int interval{0};   // Watch, Mirror, Drive
    bool together{false}; // Drive: also while a program runs
    Clock::time_point next{};
    std::string last;
};

struct Connection {
    Connection(int f, bool t) : fd(f), trusted(t) {}
    int fd;
    bool trusted;
    enum { Greeting, Open, Closing } state{Greeting};
    std::string in, out, nonce, name;
    Hmac sign_in, sign_out;
    uint32_t count_in{0}, count_out{0};
    std::map<uint16_t, Stream> streams;
    Clock::time_point heard{Clock::now()};
    Clock::time_point moved{}; // the last time when something from out was taken
};

class Daemon {
public:
    int run();

private:
    using Words = std::vector<std::string>;
    struct Program {
        Words args;
        std::string name, folder;
        long owner;
        uint16_t stream;
        std::string token{};    // the computer finds the program with it again after it has lost the connection
        std::string terminal{}; // its kind, the input comes from a pipe without it
        std::string recent{};   // the end of the output
        uint64_t total{0}, sent{0}; // bytes of the output: all, what the owner has
        std::string input{};    // came before the start
        bool input_end{false};
    };
    struct Finished { std::string token, recent; uint64_t total; int code; };

    void accept_tcp(int listener, bool trusted);
    void accept_descriptor();
    void add(int fd, bool trusted);
    void close_connection(long id);
    void read_connection(long id);
    void flush(Connection& c);
    bool greet(Connection& c, const std::string& line);
    bool frames(long id);
    void send(Connection& c, char type, uint16_t stream, std::string_view data);
    void ok(Connection& c, uint16_t stream, const std::string& text = {}) { finish(c, stream, "ok\t" + text); }
    void error(Connection& c, uint16_t stream, const std::string& text) { finish(c, stream, "error\t" + text); }
    void finish(Connection& c, uint16_t stream, const std::string& text);
    void discard(Stream& s);

    void request(long id, uint16_t stream, const Words& w);
    void data(long id, uint16_t stream, std::string_view bytes);
    void end(long id, uint16_t stream);
    static bool is(const std::optional<Program>& p, long id, uint16_t stream) { return p && p->owner == id && p->stream == stream; }
    void cancel(long id, uint16_t stream);
    void start(long id, uint16_t stream, const Words& args, bool terminal);
    void output(long id, uint16_t stream);
    void reap();

    void start_program();
    void program_output();
    void pass_output(bool all = false);
    void end_input();
    void attach(long id, uint16_t stream, const std::string& token, uint64_t from);
    void program_ended(int status);
    void stop_program(int signal);
    std::optional<std::pair<pid_t, std::string>> running() const;

    std::map<long, Connection> connections_;
    long ids_{0};
    int signals_{-1}, menu_listener_{-1}, descriptors_{-1};
    std::vector<int> menus_; // screens that show the output
    std::vector<pid_t> orphans_; // commands of connections that are gone

    // The program that has the motors and the display. It goes on when the computer is gone.
    std::optional<Program> waiting_, program_;
    std::optional<Finished> finished_; // the last one
    pid_t pid_{-1};
    int out_{-1}, in_{-1};
    Clock::time_point stop_since_{};
    struct Release { int code; Clock::time_point when; };
    std::vector<Release> held_;

    // One phone drives, the others wait.
    void end_drive(const std::string& why);
    void drive_step(Clock::time_point now);
    struct Driver { long id; uint16_t stream; };
    std::optional<Driver> driver_;
    Drive drive_;
    Clock::time_point values_{}, checked_{};
    bool program_seen_{false};
};

int listen_tcp(int port, const std::string& interface) {
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    const int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if (!interface.empty() && setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, interface.c_str(), static_cast<socklen_t>(interface.size() + 1)) < 0) {
        close(fd);
        return -1; // never open to everybody
    }
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0 || listen(fd, 4) < 0) {
        log("port %d: %s", port, std::strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

int listen_unix(const std::string& path, int type) {
    unlink(path.c_str());
    const int fd = socket(AF_UNIX, type | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    path.copy(a.sun_path, sizeof(a.sun_path) - 1);
    const mode_t old = umask(0177);
    const bool ok = bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0 && listen(fd, 4) == 0;
    umask(old);
    if (ok) return fd;
    log("%s: %s", path.c_str(), std::strerror(errno));
    close(fd);
    return -1;
}

void Daemon::add(int fd, bool trusted) {
    // Somebody in the Wi-Fi network cannot take the place of the cable.
    const auto strangers = std::ranges::count_if(connections_, [](const auto& c) { return !c.second.trusted; });
    if (connections_.size() >= kMaxClients || (!trusted && strangers >= static_cast<long>(kMaxStrangers))) { close(fd); return; }
    nonblocking(fd);
    Connection& c = connections_.try_emplace(++ids_, fd, trusted).first->second;
    c.nonce = random_bytes(16);
    c.out = "EV3LINK 1 " + serial_number() + ' ' + escape(brick_name()) + ' ' + to_hex(c.nonce) + (trusted ? " 1\n" : " 0\n");
    flush(c);
}

void Daemon::accept_tcp(int listener, bool trusted) {
    const int fd = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
    if (fd < 0) return;
    const int on = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    add(fd, trusted);
}

// ev3netd passes connections of paired Bluetooth devices.
void Daemon::accept_descriptor() {
    const int peer = accept4(descriptors_, nullptr, nullptr, SOCK_CLOEXEC);
    if (peer < 0) return;
    char byte, control[CMSG_SPACE(sizeof(int))];
    iovec io{&byte, 1};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = control;
    m.msg_controllen = sizeof(control);
    const timeval limit{1, 0};
    setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    if (recvmsg(peer, &m, MSG_CMSG_CLOEXEC) == 1)
        if (const cmsghdr* c = CMSG_FIRSTHDR(&m); c && c->cmsg_type == SCM_RIGHTS) {
            int fd;
            std::memcpy(&fd, CMSG_DATA(c), sizeof(fd));
            add(fd, true);
        }
    close(peer);
}

void Daemon::discard(Stream& s) {
    if (s.fd >= 0) close(s.fd);
    if (s.kind == Stream::Put) unlink(s.part.c_str());
    if (s.kind == Stream::Drive) {
        drive_.end();
        driver_.reset();
        hurry(false);
    }
    if (s.kind == Stream::Process && s.pid > 0) {
        kill(-s.pid, s.terminal ? SIGHUP : SIGTERM);
        orphans_.push_back(s.pid);
    }
}

void Daemon::close_connection(long id) {
    const auto it = connections_.find(id);
    if (it == connections_.end()) return;
    for (auto& [number, s] : it->second.streams) discard(s);
    if (waiting_ && waiting_->owner == id) waiting_.reset();
    if (!it->second.name.empty()) log("%s is gone", it->second.name.c_str());
    close(it->second.fd);
    connections_.erase(it);
}

void Daemon::flush(Connection& c) {
    while (!c.out.empty()) {
        const ssize_t n = ::send(c.fd, c.out.data(), c.out.size(), MSG_NOSIGNAL);
        if (n > 0) { c.out.erase(0, static_cast<size_t>(n)); c.moved = Clock::now(); continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        c.out.clear();
        c.state = Connection::Closing;
    }
}

void Daemon::send(Connection& c, char type, uint16_t stream, std::string_view data) {
    if (c.out.empty()) c.moved = Clock::now();
    do {
        const auto part = data.substr(0, kMaxFrame);
        data.remove_prefix(part.size());
        const char head[kHead] = {type, static_cast<char>(stream >> 8), static_cast<char>(stream),
                                  static_cast<char>(part.size() >> 8), static_cast<char>(part.size())};
        const uint32_t n = c.count_out++;
        const char count[4] = {static_cast<char>(n >> 24), static_cast<char>(n >> 16), static_cast<char>(n >> 8), static_cast<char>(n)};
        c.out.append(head, kHead).append(part).append(view(c.sign_out({count, 4}, {head, kHead}, part)).substr(0, kTag));
    } while (!data.empty());
    flush(c);
}

void Daemon::finish(Connection& c, uint16_t stream, const std::string& text) {
    c.streams.erase(stream);
    send(c, 'R', stream, text);
}

void Daemon::read_connection(long id) {
    Connection& c = connections_.at(id);
    char buf[16384];
    const ssize_t n = recv(c.fd, buf, sizeof(buf), 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0) return close_connection(id);
    c.heard = Clock::now();
    c.in.append(buf, static_cast<size_t>(n));
    if (c.state == Connection::Greeting) {
        const auto end = c.in.find('\n');
        if (end == std::string::npos ? c.in.size() > 1024 : !greet(c, c.in.substr(0, end))) return close_connection(id);
        if (end == std::string::npos) return;
        c.in.erase(0, end + 1);
    }
    if (c.state == Connection::Open && !frames(id)) close_connection(id);
}

// "HELLO <computer id> <name> <nonce> <proof or ->"
bool Daemon::greet(Connection& c, const std::string& line) {
    const auto w = split(line, ' ');
    if (w.size() != 5 || w[0] != "HELLO" || w[1].size() != 32 || w[3].size() != 32) return false;
    const std::string nonces = c.nonce + from_hex(w[3]);
    auto keys = load_keys();
    std::string key;
    if (const auto known = keys.find(w[1]);
        known != keys.end() && same(w[4], to_hex(view(Hmac(known->second.key)("computer", nonces, w[1])))))
        key = known->second.key;
    if (key.empty()) {
        if (!c.trusted) {
            const std::string_view no = "DENY\n";
            (void)!::send(c.fd, no.data(), no.size(), MSG_NOSIGNAL);
            log("%s has no key, it must connect once with the cable or Bluetooth", escape(w[2]).c_str());
            return false;
        }
        key = random_bytes(32);
        keys[w[1]] = {key, w[2].substr(0, 64)};
        save_keys(keys);
        c.out += "KEY " + to_hex(key) + '\n';
    } else {
        c.out += "OK " + to_hex(view(Hmac(key)("brick", nonces))) + '\n';
    }
    c.sign_in = Hmac(view(Hmac(key)("to brick", nonces)));
    c.sign_out = Hmac(view(Hmac(key)("to computer", nonces)));
    c.state = Connection::Open;
    c.name = escape(w[2]);
    log("%s is connected", c.name.c_str());
    flush(c);
    return true;
}

bool Daemon::frames(long id) {
    for (;;) {
        const auto it = connections_.find(id);
        if (it == connections_.end()) return true;
        Connection& c = it->second;
        if (c.in.size() < kHead) return true;
        const auto at = [&](size_t i) { return static_cast<unsigned char>(c.in[i]); };
        const char type = c.in[0];
        const auto stream = static_cast<uint16_t>(at(1) << 8 | at(2));
        const size_t size = static_cast<size_t>(at(3) << 8 | at(4));
        if (size > kMaxFrame) return false;
        if (c.in.size() < kHead + size + kTag) return true;
        const std::string frame = c.in.substr(0, kHead + size + kTag);
        c.in.erase(0, frame.size());
        const std::string_view all = frame, head = all.substr(0, kHead), body = all.substr(kHead, size);
        const uint32_t n = c.count_in++;
        const char count[4] = {static_cast<char>(n >> 24), static_cast<char>(n >> 16), static_cast<char>(n >> 8), static_cast<char>(n)};
        if (!same(view(c.sign_in({count, 4}, head, body)).substr(0, kTag), all.substr(kHead + size))) {
            log("%s: a wrong signature", c.name.c_str());
            return false;
        }
        switch (type) {
        case 'O': request(id, stream, split(body, '\t')); break;
        case 'D': data(id, stream, body); break;
        case 'E': end(id, stream); break;
        case 'X': cancel(id, stream); break;
        case 'P': send(c, 'P', 0, {}); break;
        default: return false;
        }
    }
}

// ---------------------------------------------------------------- requests

std::string absolute(const std::string& path) { return path.starts_with('/') ? path : kHome + (path.empty() ? "" : "/" + path); }

bool make_folders(const fs::path& folder) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    return fs::is_directory(folder, ec);
}

std::string list(const std::string& folder) {
    std::string out;
    DIR* d = opendir(folder.c_str());
    while (const dirent* e = d ? readdir(d) : nullptr) {
        const std::string name = e->d_name;
        struct stat s;
        if (name == "." || name == ".." || stat((folder + "/" + name).c_str(), &s) != 0) continue;
        out += (S_ISDIR(s.st_mode) ? 'd' : s.st_mode & 0111 ? 'x' : 'f') + std::string("\t") + std::to_string(s.st_size) + '\t' +
               std::to_string(s.st_mtime) + '\t' + escape(name) + '\n';
    }
    if (d) closedir(d);
    return out;
}

// "<sha256> <name>" of a file or all files in a folder, so that a computer sends only what has changed
std::string sums(const std::string& folder) {
    std::string out, buf(16384, '\0');
    std::error_code ec;
    const auto add = [&](const fs::path& path, const fs::path& name) {
        const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return;
        Sha256 sum;
        for (ssize_t n; (n = read(fd, buf.data(), buf.size())) > 0;) sum.add({buf.data(), static_cast<size_t>(n)});
        close(fd);
        out += to_hex(view(sum.finish())) + '\t' + escape(name.string()) + '\n';
    };
    if (fs::is_regular_file(folder, ec)) add(folder, fs::path(folder).filename());
    else
        for (auto it = fs::recursive_directory_iterator(folder, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec)) add(it->path(), it->path().lexically_relative(folder));
    return out;
}

std::string addresses() {
    std::string out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator("/sys/class/net", ec)) {
        const std::string name = e.path().filename();
        ifreq r{};
        name.copy(r.ifr_name, IFNAMSIZ - 1);
        const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (name != "lo" && ioctl(fd, SIOCGIFADDR, &r) == 0)
            out += (out.empty() ? "" : " ") + name + "=" + inet_ntoa(reinterpret_cast<sockaddr_in*>(&r.ifr_addr)->sin_addr);
        close(fd);
    }
    return out;
}

void Daemon::request(long id, uint16_t stream, const Words& w) {
    Connection& c = connections_.at(id);
    const auto arg = [&](size_t i) { return i < w.size() ? w[i] : std::string(); };
    const std::string& what = w[0];
    if (c.streams.contains(stream)) { c.state = Connection::Closing; return; }
    std::error_code ec;

    if (what == "info") {
        struct statvfs disk{};
        statvfs(kHome.c_str(), &disk);
        const auto now = running();
        send(c, 'D', stream, "{\"serial\":" + json(serial_number()) + ",\"name\":" + json(brick_name()) + ",\"model\":" + json(ev3::Board::model()) +
             ",\"kernel\":" + json(first_line("/proc/sys/kernel/osrelease")) + ",\"os\":" + json(first_line("/etc/bricked-release")) + ",\"home\":" + json(kHome) + ",\"addresses\":" + json(addresses()) +
             ",\"free\":" + std::to_string(static_cast<uint64_t>(disk.f_bavail) * disk.f_frsize) + ",\"program\":" + json(now ? now->second : "") + "}");
        return ok(c, stream);
    }
    if (what == "time") {
        // The brick has no battery for its clock.
        const long long now = std::atoll(arg(1).c_str());
        if (now > 1700000000 && std::llabs(now - static_cast<long long>(time(nullptr))) > 5) {
            const timeval t{static_cast<time_t>(now), 0};
            if (settimeofday(&t, nullptr) != 0) return error(c, stream, std::strerror(errno));
        }
        return ok(c, stream);
    }
    if (what == "list") {
        const std::string folder = absolute(arg(1));
        if (!fs::is_directory(folder, ec)) return error(c, stream, folder + " is not a folder");
        send(c, 'D', stream, list(folder));
        return ok(c, stream);
    }
    if (what == "sums") {
        send(c, 'D', stream, sums(absolute(arg(1))));
        return ok(c, stream);
    }
    if (what == "mkdir") return make_folders(absolute(arg(1))) ? ok(c, stream) : error(c, stream, std::strerror(errno));
    if (what == "remove") {
        const fs::path path = fs::path(absolute(arg(1))).lexically_normal();
        if (arg(1).empty() || path.relative_path().empty()) return error(c, stream, "this cannot be removed");
        fs::remove_all(path, ec);
        return ec ? error(c, stream, ec.message()) : ok(c, stream);
    }
    if (what == "move") {
        fs::rename(absolute(arg(1)), absolute(arg(2)), ec);
        return ec ? error(c, stream, ec.message()) : ok(c, stream);
    }
    if (what == "put") {
        Stream s(Stream::Put);
        s.path = absolute(arg(1));
        s.mode = arg(2) == "x" ? 0755 : 0644;
        s.part = s.path + ".part" + std::to_string(id) + "-" + std::to_string(stream);
        if (!make_folders(fs::path(s.path).parent_path())) return error(c, stream, "the folder cannot be created");
        s.fd = open(s.part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, s.mode);
        if (s.fd < 0) return error(c, stream, s.path + ": " + std::strerror(errno));
        c.streams.emplace(stream, std::move(s));
        return;
    }
    if (what == "get") {
        Stream s(Stream::Get);
        const std::string path = absolute(arg(1));
        if (!fs::is_regular_file(path, ec)) return error(c, stream, path + " is not a file");
        s.fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (s.fd < 0) return error(c, stream, path + ": " + std::strerror(errno));
        c.streams.emplace(stream, std::move(s));
        return;
    }
    if (what == "exec" && w.size() > 1) return start(id, stream, {"sh", "-c", arg(1)}, false);
    if (what == "shell") return start(id, stream, {"sh", "-l"}, true);
    if (what == "size") {
        const auto s = c.streams.find(static_cast<uint16_t>(std::atoi(arg(1).c_str())));
        const winsize size{static_cast<unsigned short>(std::atoi(arg(2).c_str())), static_cast<unsigned short>(std::atoi(arg(3).c_str())), 0, 0};
        if (s != c.streams.end() && s->second.terminal) ioctl(s->second.fd, TIOCSWINSZ, &size);
        return ok(c, stream);
    }
    if (what == "connect") { // a port of the brick itself, for debuggers
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(static_cast<uint16_t>(std::atoi(arg(1).c_str())));
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        Stream s(Stream::Socket);
        s.fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (::connect(s.fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
            const std::string why = std::strerror(errno);
            close(s.fd);
            return error(c, stream, why);
        }
        const int on = 1;
        setsockopt(s.fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
        const timeval limit{3, 0}; // a program that does not read must not stop everything
        setsockopt(s.fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
        c.streams.emplace(stream, std::move(s));
        return send(c, 'D', stream, {}); // it is connected
    }
    if (what == "power") {
        if (arg(1) != "off" && arg(1) != "reboot") return error(c, stream, "off or reboot");
        stop_program(SIGTERM);
        ok(c, stream);
        // PID 1 ends all programs and unmounts the card. The answer needs a moment to get out.
        if (fork() == 0) {
            clean_child();
            setsid();
            usleep(300000);
            launch::exec({arg(1) == "off" ? "poweroff" : "reboot"});
        }
        return;
    }
    if ((what == "run" && w.size() > 1) || (what == "debug" && w.size() > 2) || (what == "start" && w.size() > 3)) {
        const size_t at = what == "run" ? 1 : what == "debug" ? 2 : 3;
        const std::string path = absolute(arg(at));
        if (!fs::is_regular_file(path, ec)) return error(c, stream, path + " is not a file");
        Words args = what == "debug" ? launch::debug(path, arg(1)) : launch::command(path);
        if (args.empty()) return error(c, stream, "programs of this kind cannot be debugged");
        args.insert(args.end(), w.begin() + static_cast<long>(at) + 1, w.end());
        Stream s(Stream::Process);
        s.program = true;
        c.streams.emplace(stream, std::move(s));
        if (waiting_)
            if (const auto old = connections_.find(waiting_->owner); old != connections_.end())
                error(old->second, waiting_->stream, "another program was started");
        waiting_ = Program{args, fs::path(path).filename(), fs::path(path).parent_path(), id, stream};
        if (what == "start") { waiting_->token = arg(1); waiting_->terminal = arg(2); }
        stop_since_ = {};
        return start_program();
    }
    if (what == "attach") return attach(id, stream, arg(1), std::strtoull(arg(2).c_str(), nullptr, 10));
    if (what == "stop") {
        if (!running()) return error(c, stream, "no program is running");
        stop_program(SIGTERM);
        stop_since_ = Clock::now();
        return ok(c, stream);
    }
    if (what == "watch" || what == "mirror") {
        Stream s(what == "watch" ? Stream::Watch : Stream::Mirror);
        s.interval = std::clamp(std::atoi(arg(1).c_str()), 50, 10000);
        c.streams.emplace(stream, std::move(s));
        return;
    }
    if (what == "screen") {
        const std::string picture = screen();
        if (picture.empty()) return error(c, stream, "the display cannot be read");
        send(c, 'D', stream, picture);
        return ok(c, stream);
    }
    if (what == "key") {
        static const std::map<std::string, int> codes = {{"up", KEY_UP}, {"down", KEY_DOWN}, {"left", KEY_LEFT}, {"right", KEY_RIGHT},
                                                         {"enter", KEY_ENTER}, {"back", KEY_BACKSPACE}};
        const auto code = codes.find(arg(1));
        if (code == codes.end()) return error(c, stream, "unknown button");
        if (!press(code->second, true)) return error(c, stream, "the buttons cannot be used");
        held_.push_back({code->second, Clock::now() + Ms(std::clamp(arg(2).empty() ? 80 : std::atoi(arg(2).c_str()), 30, 6000))});
        return ok(c, stream);
    }
    if (what == "drive") {
        const bool together = arg(2) == "together";
        if (driver_) return error(c, stream, driver_->id == id ? "it is driven already" : unescape(connections_.at(driver_->id).name) + " is driving");
        if (const auto now = running(); now && !together) return error(c, stream, now->second + " is running");
        Stream s(Stream::Drive);
        s.interval = 100;
        s.together = together;
        c.streams.emplace(stream, std::move(s));
        driver_ = Driver{id, stream};
        drive_.start(Ms(std::clamp(std::atoi(arg(1).c_str()), 200, 3000)));
        program_seen_ = running().has_value();
        hurry(true);
        return send(c, 'D', stream, {}); // it can start
    }
    if (what == "zero" || what == "turn") {
        const size_t motor = arg(1).size() == 1 ? static_cast<size_t>(arg(1)[0] - 'A') : 4;
        if (motor > 3) return error(c, stream, "the motor is A, B, C or D");
        auto& m = all_motors()[motor];
        if (!m.is_connected()) return error(c, stream, "motor " + arg(1) + " is not connected");
        const int value = std::clamp(std::atoi(arg(2).c_str()), -1000000, 1000000);
        if (what == "zero") drive_.set_zero(motor, value);
        else if (!m.run_angle(value, m.max_speed() * std::clamp(std::atoi(arg(3).c_str()), 1, 100) / 100, ev3::Stop::Hold, false))
            return error(c, stream, ev3::last_error());
        return ok(c, stream);
    }
    if (what == "tone") {
        ev3::Sound::play_tone(std::clamp(std::atoi(arg(1).c_str()), 0, 20000), std::clamp(std::atoi(arg(2).c_str()), 1, 10000), -1, false);
        return ok(c, stream);
    }
    if (what == "play") return ev3::Sound::play_file(absolute(arg(1)), false) ? ok(c, stream) : error(c, stream, ev3::Sound::last_error());
    if (what == "quiet") {
        ev3::Sound::stop();
        return ok(c, stream);
    }
    if (what == "led") {
        static const std::map<std::string, ev3::LedColor> colors = {{"off", ev3::LedColor::Off}, {"green", ev3::LedColor::Green},
                                                                    {"red", ev3::LedColor::Red}, {"orange", ev3::LedColor::Orange}};
        const auto color = colors.find(arg(1));
        if (color == colors.end()) return error(c, stream, "off, green, red or orange");
        ev3::Leds::set(color->second);
        return ok(c, stream);
    }
    error(c, stream, "unknown request " + what);
}

void Daemon::end_drive(const std::string& why) {
    const auto [id, stream] = *driver_;
    Connection& c = connections_.at(id);
    discard(c.streams.at(stream));
    error(c, stream, why);
}

// After everything that has come is read
void Daemon::drive_step(Clock::time_point now) {
    if (!driver_) return;
    Connection& c = connections_.at(driver_->id);
    if (now - checked_ > Ms(200)) {
        checked_ = now;
        const auto program = running();
        if (program && !c.streams.at(driver_->stream).together) return end_drive(program->second + " is running");
        if (program_seen_ && !program) drive_.forget(); // its end resets the motors
        program_seen_ = program.has_value();
    }
    if (drive_.fresh()) {
        drive_.apply();
        // The values are longer, they must not delay the answers.
        const bool values = c.out.empty() && now - values_ > Ms(c.streams.at(driver_->stream).interval);
        if (values) values_ = now;
        send(c, 'D', driver_->stream, drive_.answer(values));
    } else if (now >= drive_.limit()) {
        drive_.stop(ev3::Stop::Brake);
        log("%s is silent, the motors stop", c.name.c_str());
    }
}

void Daemon::data(long id, uint16_t stream, std::string_view bytes) {
    Connection& c = connections_.at(id);
    const auto it = c.streams.find(stream);
    if (it == c.streams.end()) return; // it has ended in the meantime
    Stream& s = it->second;
    if (s.kind == Stream::Put) {
        while (!bytes.empty()) {
            const ssize_t n = write(s.fd, bytes.data(), bytes.size());
            if (n <= 0) {
                const std::string why = std::strerror(errno);
                discard(s);
                return error(c, stream, why);
            }
            bytes.remove_prefix(static_cast<size_t>(n));
        }
    } else if (s.kind == Stream::Drive) {
        if (!drive_.take(bytes)) end_drive("a wrong frame");
    } else if (s.kind == Stream::Socket) {
        while (!bytes.empty()) {
            const ssize_t n = ::send(s.fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
            if (n <= 0) {
                discard(s);
                return error(c, stream, "the connection was closed");
            }
            bytes.remove_prefix(static_cast<size_t>(n));
        }
    } else if (s.kind == Stream::Process) {
        if (is(waiting_, id, stream) && waiting_->input.size() < kFull) waiting_->input.append(bytes);
        const int to = !s.program ? s.fd : is(program_, id, stream) ? in_ : -1;
        if (to >= 0) (void)!write(to, bytes.data(), bytes.size()); // a program that does not read loses it
    }
}

void Daemon::end(long id, uint16_t stream) {
    Connection& c = connections_.at(id);
    const auto it = c.streams.find(stream);
    if (it == c.streams.end()) return;
    Stream& s = it->second;
    if (is(waiting_, id, stream)) waiting_->input_end = true;
    if (is(program_, id, stream)) end_input();
    if (s.kind == Stream::Socket) shutdown(s.fd, SHUT_WR);
    if (s.kind == Stream::Drive) {
        discard(s);
        return ok(c, stream);
    }
    if (s.kind != Stream::Put) return;
    fchmod(s.fd, static_cast<mode_t>(s.mode));
    // Written completely before it gets its name, the brick may be switched off at any time.
    const bool good = fsync(s.fd) == 0 && rename(s.part.c_str(), s.path.c_str()) == 0;
    const std::string why = good ? "" : std::strerror(errno);
    discard(s);
    good ? ok(c, stream) : error(c, stream, why);
}

void Daemon::cancel(long id, uint16_t stream) {
    Connection& c = connections_.at(id);
    const auto it = c.streams.find(stream);
    if (it == c.streams.end()) return;
    Stream& s = it->second;
    if (s.kind == Stream::Process) {
        if (s.program && is(waiting_, id, stream)) {
            waiting_.reset();
            return error(c, stream, "stopped");
        }
        if (s.program) { stop_program(SIGTERM); stop_since_ = Clock::now(); }
        else kill(-s.pid, s.terminal ? SIGHUP : SIGTERM);
        return; // the result comes when it ends
    }
    discard(s);
    error(c, stream, "stopped");
}

void Daemon::start(long id, uint16_t stream, const Words& args, bool terminal) {
    Connection& c = connections_.at(id);
    Stream s(Stream::Process);
    s.terminal = terminal;
    int ends[2] = {-1, -1};
    if (!terminal && pipe2(ends, O_CLOEXEC) != 0) return error(c, stream, std::strerror(errno));
    s.pid = terminal ? forkpty(&s.fd, nullptr, nullptr, nullptr) : fork();
    if (s.pid == 0) {
        clean_child();
        if (terminal) {
            setenv("TERM", "xterm", 1);
        } else {
            setpgid(0, 0);
            dup2(open("/dev/null", O_RDONLY), 0);
            dup2(ends[1], 1);
            dup2(ends[1], 2);
        }
        setenv("HOME", "/home/root", 0);
        if (chdir(kHome.c_str()) != 0 && chdir("/") != 0) {}
        launch::exec(args);
    }
    if (!terminal) { close(ends[1]); s.fd = ends[0]; }
    if (s.pid < 0) { close(s.fd); return error(c, stream, std::strerror(errno)); }
    if (!terminal) setpgid(s.pid, s.pid);
    fcntl(s.fd, F_SETFD, FD_CLOEXEC);
    nonblocking(s.fd);
    c.streams.emplace(stream, std::move(s));
}

// Output of a command or a terminal, or the next part of a file
void Daemon::output(long id, uint16_t stream) {
    Connection& c = connections_.at(id);
    Stream& s = c.streams.at(stream);
    char buf[8192];
    const ssize_t n = read(s.fd, buf, sizeof(buf));
    if (n > 0) return send(c, 'D', stream, {buf, static_cast<size_t>(n)});
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    close(s.fd);
    s.fd = -1;
    if (s.kind == Stream::Socket) return ok(c, stream);
    if (s.kind == Stream::Get) n == 0 ? ok(c, stream) : error(c, stream, "the file cannot be read");
}

// ---------------------------------------------------------------- the program

// Also one that was started from the menu
std::optional<std::pair<pid_t, std::string>> Daemon::running() const {
    if (pid_ > 0) return std::pair(pid_, program_->name);
    const auto w = split(first_line(kRun + "/program"), '\t');
    const pid_t pid = std::atoi(w[0].c_str());
    if (w.size() != 2 || pid <= 1 || kill(pid, 0) != 0) return std::nullopt;
    return std::pair(pid, w[1]);
}

void Daemon::stop_program(int signal) {
    if (const auto now = running()) kill(-now->first, signal);
}

void Daemon::start_program() {
    if (running()) { // first it must give the motors and the display back
        if (stop_since_ == Clock::time_point{}) {
            stop_program(SIGTERM);
            stop_since_ = Clock::now();
        }
        return;
    }
    stop_since_ = {};
    program_ = *std::exchange(waiting_, std::nullopt);
    finished_.reset();
    // C and C++ write every line at once only to a terminal.
    int out[2], in[2];
    if (!launch::terminal(out)) return program_ended(127 << 8);
    if (!program_->terminal.empty()) {
        in[0] = fcntl(out[1], F_DUPFD_CLOEXEC, 0);
        in[1] = fcntl(out[0], F_DUPFD_CLOEXEC, 0);
    } else if (pipe2(in, O_CLOEXEC) != 0) {
        close(out[0]);
        close(out[1]);
        return program_ended(127 << 8);
    }
    // A Java program needs the processor at once, the governor is too slow.
    std::ofstream("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor") << "performance\n";
    pid_ = fork();
    if (pid_ == 0) {
        clean_child();
        setpgid(0, 0);
        dup2(in[0], 0);
        dup2(out[1], 1);
        dup2(out[1], 2);
        setenv("HOME", "/home/root", 0);
        setenv("TERM", program_->terminal == "xterm" ? "xterm" : "dumb", 1);
        if (chdir(program_->folder.c_str()) != 0) {}
        launch::exec(program_->args);
    }
    close(out[1]);
    close(in[0]);
    out_ = out[0];
    in_ = in[1];
    nonblocking(out_);
    nonblocking(in_);
    if (pid_ < 0) return program_ended(127 << 8);
    setpgid(pid_, pid_);
    (void)!write(in_, program_->input.data(), program_->input.size());
    if (program_->input_end) end_input();
    log("runs %s", program_->name.c_str());
    // the menu looks for this file
    std::ofstream(kRun + "/program.new") << pid_ << '\t' << escape(program_->name) << '\n';
    rename((kRun + "/program.new").c_str(), (kRun + "/program").c_str());
}

void Daemon::end_input() {
    if (in_ < 0) return;
    if (!program_->terminal.empty()) (void)!write(in_, "\4", 1);
    close(in_);
    in_ = -1;
}

std::string lost_text(uint64_t bytes) { return "\n[" + std::to_string(bytes) + " bytes of the output are lost]\n"; }

// Gives the owner the output that it does not have yet. It goes on where it was when the owner has lost its connection.
void Daemon::pass_output(bool all) {
    Program& p = *program_;
    const auto it = connections_.find(p.owner);
    if (it == connections_.end()) return;
    Connection& c = it->second;
    if (const uint64_t first = p.total - p.recent.size(); p.sent < first) {
        const std::string gap = lost_text(first - p.sent);
        send(c, 'D', p.stream, gap);
        // the owner counts what it gets
        p.sent += gap.size();
        p.total = p.sent + p.recent.size();
    }
    while (p.sent < p.total && (all || c.out.size() < kFull)) {
        const auto part = std::string_view(p.recent).substr(p.recent.size() - (p.total - p.sent), kMaxFrame);
        send(c, 'D', p.stream, part);
        p.sent += part.size();
    }
}

// A computer comes back to a program that it has started, or shows one that another computer has started.
void Daemon::attach(long id, uint16_t stream, const std::string& token, uint64_t from) {
    Connection& c = connections_.at(id);
    if (program_ && (token.empty() || token == program_->token)) {
        if (const auto old = connections_.find(program_->owner); old != connections_.end() && old->second.streams.contains(program_->stream))
            error(old->second, program_->stream, "the program is shown in another place");
        Stream s(Stream::Process);
        s.program = true;
        c.streams.emplace(stream, std::move(s));
        program_->owner = id;
        program_->stream = stream;
        program_->sent = std::min(token.empty() ? program_->total - program_->recent.size() : from, program_->total);
        send(c, 'D', stream, {}); // it is found
        return pass_output();
    }
    if (finished_ && !token.empty() && token == finished_->token) {
        const Finished& f = *finished_;
        send(c, 'D', stream, {});
        uint64_t missing = f.total - std::min(from, f.total);
        if (missing > f.recent.size()) {
            send(c, 'D', stream, lost_text(missing - f.recent.size()));
            missing = f.recent.size();
        }
        if (missing) send(c, 'D', stream, std::string_view(f.recent).substr(f.recent.size() - missing));
        return ok(c, stream, std::to_string(f.code));
    }
    error(c, stream, running() ? "this program was not started from a computer" : "the program does not run any more");
}

void Daemon::program_output() {
    char buf[4096];
    const ssize_t n = read(out_, buf, sizeof(buf));
    if (n == 0 || (n < 0 && errno == EIO)) { close(out_); out_ = -1; } // a terminal ends with an error
    if (n <= 0) return;
    const std::string_view text(buf, static_cast<size_t>(n));
    program_->recent.append(text);
    program_->total += text.size();
    if (program_->recent.size() > kRecent + kRecent / 2) program_->recent.erase(0, program_->recent.size() - kRecent);
    pass_output();
    for (int& m : menus_) // a menu that is too slow loses lines
        if (::send(m, text.data(), text.size(), MSG_NOSIGNAL | MSG_DONTWAIT) < 0 && errno != EAGAIN) { close(m); m = -1; }
    std::erase(menus_, -1);
}

void Daemon::program_ended(int status) {
    if (pid_ > 0) kill(-pid_, SIGKILL); // what it has started could still drive the motors
    for (size_t limit = 0; out_ >= 0 && limit < 32; ++limit) {
        pollfd p{out_, POLLIN, 0};
        if (poll(&p, 1, 0) <= 0) break;
        program_output();
    }
    for (int* fd : {&out_, &in_}) { if (*fd >= 0) close(*fd); *fd = -1; }
    pid_ = -1;
    reset_hardware();
    drive_.forget();
    program_seen_ = false;
    unlink((kRun + "/program").c_str());
    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    const std::string last = '\0' + std::to_string(code); // the menu shows how it ended
    for (const int m : menus_) {
        (void)!::send(m, last.data(), last.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
        close(m);
    }
    menus_.clear();
    pass_output(true);
    log("%s has ended (%d)", program_->name.c_str(), code);
    const Program done = *std::exchange(program_, std::nullopt);
    finished_ = Finished{done.token, done.recent, done.total, code};
    if (const auto c = connections_.find(done.owner); c != connections_.end()) ok(c->second, done.stream, std::to_string(code));
}

void Daemon::reap() {
    int status;
    if (pid_ > 0 && waitpid(pid_, &status, WNOHANG) == pid_) program_ended(status);
    for (auto& [id, c] : connections_) {
        std::vector<std::pair<uint16_t, int>> done;
        for (auto& [number, s] : c.streams)
            if (s.kind == Stream::Process && s.pid > 0 && waitpid(s.pid, &status, WNOHANG) == s.pid) done.emplace_back(number, status);
        for (const auto& [number, result] : done) {
            Stream& s = c.streams.at(number);
            for (int i = 0; s.fd >= 0 && i < 32; ++i) {
                pollfd p{s.fd, POLLIN, 0};
                if (poll(&p, 1, 0) <= 0) break;
                output(id, number);
            }
            if (s.fd >= 0) close(s.fd);
            ok(c, number, std::to_string(WIFEXITED(result) ? WEXITSTATUS(result) : 128 + WTERMSIG(result)));
        }
    }
    std::erase_if(orphans_, [&](pid_t p) { return waitpid(p, &status, WNOHANG) != 0; });
}

// ---------------------------------------------------------------- loop

int Daemon::run() {
    sigset_t mask;
    sigemptyset(&mask);
    for (const int s : {SIGCHLD, SIGTERM, SIGINT}) sigaddset(&mask, s);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    signal(SIGPIPE, SIG_IGN);
    signals_ = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    unlink((kRun + "/program").c_str());
    make_folders(kHome);

    const int port = std::atoi(env("EV3LINK_PORT", std::to_string(kPort).c_str()).c_str());
    const int wifi = listen_tcp(port, "");
    int cable = listen_tcp(port + kTrustedPort - kPort, kTrustedInterface);
    descriptors_ = listen_unix(kRun + "/link.sock", SOCK_SEQPACKET);
    menu_listener_ = listen_unix(kRun + "/program.sock", SOCK_STREAM);

    for (;;) {
        auto now = Clock::now();
        auto wake = now + Ms(3600 * 1000);
        std::vector<pollfd> fds;
        std::vector<std::pair<long, int>> what; // connection and stream, -1 for the connection itself
        const auto watch = [&](int fd, short events, long id = 0, int stream = -1) {
            if (fd >= 0) { fds.push_back({fd, events, 0}); what.emplace_back(id, stream); }
        };
        for (const int fd : {signals_, wifi, cable, descriptors_, menu_listener_}) watch(fd, POLLIN);
        const auto owner = program_ ? connections_.find(program_->owner) : connections_.end();
        if (owner == connections_.end() || owner->second.out.size() < kFull || now - owner->second.moved > kStalled) watch(out_, POLLIN);
        else wake = std::min(wake, owner->second.moved + kStalled + Ms(1));
        for (auto& [id, c] : connections_) {
            watch(c.fd, static_cast<short>(POLLIN | (c.out.empty() ? 0 : POLLOUT)), id);
            wake = std::min(wake, c.heard + Ms(20000));
            for (auto& [number, s] : c.streams) {
                if (s.kind == Stream::Watch || s.kind == Stream::Mirror) wake = std::min(wake, s.next);
                else if (s.kind != Stream::Put && c.out.size() < kFull) watch(s.fd, POLLIN, id, number);
            }
        }
        if (cable < 0) { // ev3netd creates the bridge a moment later
            cable = listen_tcp(port + kTrustedPort - kPort, kTrustedInterface);
            if (cable < 0) wake = std::min(wake, now + Ms(1000));
            else watch(cable, POLLIN);
        }
        for (const auto& h : held_) wake = std::min(wake, h.when);
        if (driver_) wake = std::min({wake, drive_.limit(), now + Ms(250)});
        if (waiting_ || stop_since_ != Clock::time_point{}) wake = std::min(wake, now + Ms(50));
        // nobody is here, so there is nothing to wait for but new connections
        const int timeout = static_cast<int>(std::clamp<long long>(std::chrono::ceil<Ms>(wake - now).count(), 0, 3600 * 1000));
        if (poll(fds.data(), fds.size(), timeout) < 0 && errno != EINTR) return 1;

        for (size_t i = 0; i < fds.size(); ++i) {
            const auto& p = fds[i];
            if (!p.revents) continue;
            if (p.fd == signals_ && what[i].first == 0) {
                signalfd_siginfo info;
                bool quit = false;
                while (read(signals_, &info, sizeof(info)) == static_cast<ssize_t>(sizeof(info))) quit |= info.ssi_signo != SIGCHLD;
                if (quit) {
                    if (pid_ > 0) { kill(-pid_, SIGTERM); usleep(200000); kill(-pid_, SIGKILL); reset_hardware(); unlink((kRun + "/program").c_str()); }
                    return 0;
                }
                reap();
            } else if (what[i].first == 0) {
                if (p.fd == wifi) accept_tcp(wifi, false);
                else if (p.fd == cable) accept_tcp(cable, true);
                else if (p.fd == descriptors_) accept_descriptor();
                else if (p.fd == menu_listener_) {
                    const int m = accept4(menu_listener_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
                    if (m >= 0 && pid_ > 0) {
                        const auto end = std::string_view(program_->recent).substr(program_->recent.size() - std::min<size_t>(program_->recent.size(), 4096));
                        (void)!::send(m, end.data(), end.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
                        menus_.push_back(m);
                    }
                    else if (m >= 0) close(m);
                } else if (p.fd == out_) program_output();
            } else if (const auto c = connections_.find(what[i].first); c != connections_.end()) {
                if (what[i].second < 0) {
                    if (p.revents & POLLOUT) flush(c->second);
                    if (p.revents & (POLLIN | POLLHUP | POLLERR)) read_connection(what[i].first);
                } else if (const auto s = c->second.streams.find(static_cast<uint16_t>(what[i].second)); s != c->second.streams.end() && s->second.fd == p.fd) {
                    output(what[i].first, static_cast<uint16_t>(what[i].second));
                }
            }
        }

        now = Clock::now();
        if (program_) pass_output();
        drive_step(now);
        std::erase_if(held_, [&](const Release& h) { return now >= h.when && (press(h.code, false), true); });
        if (stop_since_ != Clock::time_point{}) {
            if (!running()) stop_since_ = {};
            else if (now - stop_since_ > Ms(500)) stop_program(SIGKILL);
        }
        // The menu deletes the file when it has finished with its own program.
        if (waiting_ && (!running() || stop_since_ == Clock::time_point{})) start_program();
        std::vector<long> gone;
        std::string state, picture;
        for (auto& [id, c] : connections_) {
            if (c.state == Connection::Closing || now - c.heard > Ms(20000)) { gone.push_back(id); continue; }
            for (auto& [number, s] : c.streams) {
                if ((s.kind != Stream::Watch && s.kind != Stream::Mirror) || now < s.next) continue;
                s.next = now + Ms(s.interval);
                if (!c.out.empty()) continue; // Bluetooth is busy with something else
                if (s.kind == Stream::Mirror) { // only a picture that has changed
                    if (picture.empty()) picture = screen();
                    if (picture != s.last) send(c, 'D', number, s.last = picture);
                    continue;
                }
                if (state.empty()) { const auto r = running(); state = state_json(r ? r->second : ""); }
                if (state != s.last) send(c, 'D', number, s.last = state);
            }
        }
        for (const long id : gone) close_connection(id);
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "forget") return unlink(kKeys.c_str()) == 0 || errno == ENOENT ? 0 : 1;
    return Daemon().run();
}
