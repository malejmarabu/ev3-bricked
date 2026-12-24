#include "util.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <ifaddrs.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace netd {

void log(const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    const auto now = std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    std::fprintf(stderr, "[%9.3f] %s\n", now, text);
}

// ---------------------------------------------------------------- Loop

Loop::Loop() {
    sigset_t mask;
    sigemptyset(&mask);
    for (int s : {SIGCHLD, SIGTERM, SIGINT}) sigaddset(&mask, s);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    signal(SIGPIPE, SIG_IGN);
    signal_fd_ = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    watch(signal_fd_, POLLIN, [this](short) {
        signalfd_siginfo info;
        while (read(signal_fd_, &info, sizeof(info)) == sizeof(info)) {
            if (info.ssi_signo != SIGCHLD) quit();
        }
        reap();
    });
}

void Loop::watch(int fd, short events, FdHandler handler) {
    watches_[fd] = std::make_shared<Watch>(Watch{fd, events, std::move(handler)});
}

void Loop::unwatch(int fd) { watches_.erase(fd); }

void Loop::timer(const std::string& key, Ms delay, std::function<void()> handler) {
    timers_[key] = {Clock::now() + delay, std::move(handler)};
}

void Loop::cancel(const std::string& key) { timers_.erase(key); }

pid_t Loop::fork_child(const std::function<void()>& child, ExitHandler on_exit) {
    const pid_t pid = fork();
    if (pid == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        signal(SIGPIPE, SIG_DFL);
        child();
        _exit(127);
    }
    if (pid > 0) children_[pid] = std::move(on_exit);
    return pid;
}

static void exec_args(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
}

static void null_stdin() {
    if (const int fd = open("/dev/null", O_RDONLY); fd > 0) {
        dup2(fd, 0);
        close(fd);
    }
}

pid_t Loop::spawn(const std::vector<std::string>& args, ExitHandler on_exit,
                  const std::vector<std::string>& env) {
    return fork_child([&] {
        null_stdin();
        for (const auto& e : env) putenv(const_cast<char*>(e.c_str()));
        exec_args(args);
        std::fprintf(stderr, "cannot run %s: %s\n", args[0].c_str(), std::strerror(errno));
    }, std::move(on_exit));
}

void Loop::stop(pid_t& pid) {
    if (pid <= 0) return;
    if (children_.contains(pid)) {
        children_[pid] = nullptr;
        kill(pid, SIGTERM);
        timer("kill" + std::to_string(pid), Ms(3000), [this, p = pid] {
            if (children_.contains(p)) kill(p, SIGKILL);
        });
    }
    pid = -1;
}

void Loop::reap() {
    // Only our own children, in case somebody else waits for others.
    std::vector<std::pair<ExitHandler, int>> done;
    for (auto it = children_.begin(); it != children_.end();) {
        int status = 0;
        if (waitpid(it->first, &status, WNOHANG) == it->first) {
            cancel("kill" + std::to_string(it->first));
            if (it->second) done.emplace_back(std::move(it->second), status);
            it = children_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& [handler, status] : done) handler(status);
}

void Loop::run() {
    std::vector<pollfd> fds;
    while (running_) {
        int timeout = -1;
        const auto now = Clock::now();
        for (const auto& [key, t] : timers_) {
            const auto left = std::chrono::ceil<Ms>(t.when - now).count();
            const int ms = static_cast<int>(std::clamp<long long>(left, 0, 3600 * 1000));
            timeout = timeout < 0 ? ms : std::min(timeout, ms);
        }
        fds.clear();
        for (const auto& [fd, w] : watches_) fds.push_back({fd, w->events, 0});
        if (poll(fds.data(), fds.size(), timeout) < 0 && errno != EINTR) {
            log("poll: %s", std::strerror(errno));
            return;
        }
        for (const auto& p : fds) {
            if (!p.revents) continue;
            // A handler may remove or replace any watch.
            const auto it = watches_.find(p.fd);
            if (it == watches_.end()) continue;
            const auto keep = it->second;
            keep->handler(p.revents);
        }
        std::vector<std::string> due;
        const auto after = Clock::now();
        for (const auto& [key, t] : timers_)
            if (t.when <= after) due.push_back(key);
        for (const auto& key : due) {
            const auto it = timers_.find(key);
            if (it == timers_.end() || it->second.when > after) continue;
            const auto handler = std::move(it->second.handler);
            timers_.erase(it);
            handler();
        }
    }
    for (const auto& [pid, handler] : children_) kill(pid, SIGTERM);
}

int run(const std::vector<std::string>& args) {
    const pid_t pid = fork();
    if (pid == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        null_stdin();
        if (const int fd = open("/dev/null", O_WRONLY); fd >= 0) dup2(fd, 2);
        exec_args(args);
        _exit(127);
    }
    int status = -1;
    while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// ---------------------------------------------------------------- files

static std::string read_some(const std::string& path) {
    std::string out;
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return out;
    char buf[512];
    const ssize_t n = read(fd, buf, sizeof(buf));
    if (n > 0) out.assign(buf, static_cast<size_t>(n));
    close(fd);
    return out;
}

std::string read_line(const std::string& path) {
    const std::string text = read_some(path);
    return trim(std::string_view(text).substr(0, text.find('\n')));
}

bool write_file(const std::string& path, std::string_view text) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    const bool ok = write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    close(fd);
    return ok;
}

bool write_file_atomic(const std::string& path, std::string_view text, int mode) {
    const std::string tmp = path + ".new";
    const int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return false;
    bool ok = write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    ok = fchmod(fd, static_cast<mode_t>(mode)) == 0 && ok;
    ok = fsync(fd) == 0 && ok;
    close(fd);
    return ok && rename(tmp.c_str(), path.c_str()) == 0;
}

bool exists(const std::string& path) { return access(path.c_str(), F_OK) == 0; }

// ---------------------------------------------------------------- text

std::string trim(std::string_view text) {
    const auto b = text.find_first_not_of(" \t\r\n");
    if (b == std::string_view::npos) return {};
    return std::string(text.substr(b, text.find_last_not_of(" \t\r\n") - b + 1));
}

std::vector<std::string> split(std::string_view text, char separator) {
    std::vector<std::string> out;
    for (size_t start = 0;;) {
        const auto end = text.find(separator, start);
        out.emplace_back(text.substr(start, end - start));
        if (end == std::string_view::npos) return out;
        start = end + 1;
    }
}

std::string escape(std::string_view text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : text) {
        if (c < 0x20 || c == 0x7F || c == '%') {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

std::string unescape(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && isxdigit(static_cast<unsigned char>(text[i + 1])) &&
            isxdigit(static_cast<unsigned char>(text[i + 2]))) {
            const char digits[3] = {text[i + 1], text[i + 2], 0};
            out += static_cast<char>(std::strtol(digits, nullptr, 16));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

// ---------------------------------------------------------------- interfaces

namespace iface {

namespace {
int control_socket() {
    static const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    return fd;
}

ifreq request(const std::string& name) {
    ifreq r{};
    name.copy(r.ifr_name, IFNAMSIZ - 1);
    return r;
}

bool parse_ip(const std::string& text, sockaddr& out) {
    sockaddr_in in{};
    in.sin_family = AF_INET;
    if (inet_pton(AF_INET, text.c_str(), &in.sin_addr) != 1) return false;
    std::memcpy(&out, &in, sizeof(in));
    return true;
}
} // namespace

bool present(const std::string& name) { return !name.empty() && exists("/sys/class/net/" + name); }

bool carrier(const std::string& name) { return read_line("/sys/class/net/" + name + "/carrier") == "1"; }

bool up(const std::string& name, bool on) {
    auto r = request(name);
    if (ioctl(control_socket(), SIOCGIFFLAGS, &r) < 0) return false;
    const short flags = static_cast<short>(on ? r.ifr_flags | IFF_UP : r.ifr_flags & ~IFF_UP);
    if (flags == r.ifr_flags) return true;
    r.ifr_flags = flags;
    return ioctl(control_socket(), SIOCSIFFLAGS, &r) == 0;
}

int index(const std::string& name) { return static_cast<int>(if_nametoindex(name.c_str())); }

std::string ipv4(const std::string& name) {
    auto r = request(name);
    if (ioctl(control_socket(), SIOCGIFADDR, &r) < 0) return {};
    sockaddr_in in{};
    std::memcpy(&in, &r.ifr_addr, sizeof(in));
    char buf[INET_ADDRSTRLEN];
    return in.sin_addr.s_addr && inet_ntop(AF_INET, &in.sin_addr, buf, sizeof(buf)) ? buf : "";
}

bool set_ipv4(const std::string& name, const std::string& address, const std::string& mask) {
    auto r = request(name);
    if (!parse_ip(address.empty() ? "0.0.0.0" : address, r.ifr_addr)) return false;
    if (ioctl(control_socket(), SIOCSIFADDR, &r) < 0) return false;
    if (address.empty()) return true;
    return parse_ip(mask, r.ifr_netmask) && ioctl(control_socket(), SIOCSIFNETMASK, &r) == 0;
}

bool set_mac(const std::string& name, const std::string& mac) {
    auto r = request(name);
    unsigned b[6];
    if (std::sscanf(mac.c_str(), "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6)
        return false;
    r.ifr_hwaddr.sa_family = ARPHRD_ETHER;
    for (int i = 0; i < 6; ++i) r.ifr_hwaddr.sa_data[i] = static_cast<char>(b[i]);
    return ioctl(control_socket(), SIOCSIFHWADDR, &r) == 0;
}

bool add_bridge(const std::string& bridge) {
    return ioctl(control_socket(), SIOCBRADDBR, bridge.c_str()) == 0 || errno == EEXIST;
}

bool bridge_add(const std::string& bridge, const std::string& port) {
    if (exists("/sys/class/net/" + bridge + "/brif/" + port)) return true;
    auto r = request(bridge);
    r.ifr_ifindex = index(port);
    return r.ifr_ifindex && ioctl(control_socket(), SIOCBRADDIF, &r) == 0;
}

std::vector<std::string> bridge_ports(const std::string& bridge) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator("/sys/class/net/" + bridge + "/brif", ec))
        out.push_back(e.path().filename().string());
    return out;
}

std::vector<Address> addresses() {
    std::vector<Address> out;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return out;
    for (const ifaddrs* a = list; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK)) continue;
        char buf[INET_ADDRSTRLEN];
        const auto* in = reinterpret_cast<const sockaddr_in*>(a->ifa_addr);
        if (inet_ntop(AF_INET, &in->sin_addr, buf, sizeof(buf)))
            out.push_back({a->ifa_name, buf, index(a->ifa_name)});
    }
    freeifaddrs(list);
    return out;
}

std::string default_route(std::string* interface) {
    FILE* f = std::fopen("/proc/net/route", "re");
    if (!f) return {};
    char line[256], name[32];
    unsigned long dest, gateway, flags, refs, use, metric, best = ~0UL;
    std::string out;
    while (std::fgets(line, sizeof(line), f)) {
        if (std::sscanf(line, "%31s %lx %lx %lx %lu %lu %lu", name, &dest, &gateway, &flags, &refs,
                        &use, &metric) == 7 && dest == 0 && gateway != 0 && metric < best) {
            const in_addr a{static_cast<in_addr_t>(gateway)};
            char buf[INET_ADDRSTRLEN];
            out = inet_ntop(AF_INET, &a, buf, sizeof(buf));
            if (interface) *interface = name;
            best = metric;
        }
    }
    std::fclose(f);
    return out;
}

} // namespace iface
} // namespace netd
