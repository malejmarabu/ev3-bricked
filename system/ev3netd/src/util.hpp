// Event loop, child processes and small helpers of ev3netd.
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <sys/types.h>
#include <vector>

namespace netd {

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::milliseconds;

[[gnu::format(printf, 1, 2)]] void log(const char* format, ...);

// Single-threaded loop: file descriptors, timers and child processes.
class Loop {
public:
    Loop();

    using FdHandler = std::function<void(short revents)>;
    using ExitHandler = std::function<void(int status)>;

    void watch(int fd, short events, FdHandler handler);
    void unwatch(int fd);

    // Timers have an owner key: starting a timer with the same key replaces it.
    void timer(const std::string& key, Ms delay, std::function<void()> handler);
    void cancel(const std::string& key);

    // Starts a program. The handler runs when it exits.
    pid_t spawn(const std::vector<std::string>& args, ExitHandler on_exit = nullptr,
                const std::vector<std::string>& env = {});
    // Runs code in a child process that must not return.
    pid_t fork_child(const std::function<void()>& child, ExitHandler on_exit);
    // Terminates a program without calling its handler.
    void stop(pid_t& pid);

    void run();
    void quit() { running_ = false; }

private:
    struct Watch { int fd; short events; FdHandler handler; };
    struct Timer { Clock::time_point when; std::function<void()> handler; };
    void reap();

    std::map<int, std::shared_ptr<Watch>> watches_;
    std::map<std::string, Timer> timers_;
    std::map<pid_t, ExitHandler> children_;
    int signal_fd_{-1};
    bool running_{true};
};

// Runs a short command and waits for it (modprobe and the like).
int run(const std::vector<std::string>& args);

// Files
std::string read_line(const std::string& path);
bool write_file(const std::string& path, std::string_view text);
bool write_file_atomic(const std::string& path, std::string_view text, int mode = 0644);
bool exists(const std::string& path);

// Text
std::string trim(std::string_view text);
std::vector<std::string> split(std::string_view text, char separator);
// Keeps replies line based: control characters, tabs and % become %XX.
std::string escape(std::string_view text);
std::string unescape(std::string_view text);

// Network interfaces
namespace iface {
bool present(const std::string& name);
bool carrier(const std::string& name);
bool up(const std::string& name, bool on = true);
int index(const std::string& name);
std::string ipv4(const std::string& name);
// Empty address removes it.
bool set_ipv4(const std::string& name, const std::string& address, const std::string& mask);
bool set_mac(const std::string& name, const std::string& mac);
bool add_bridge(const std::string& bridge);
bool bridge_add(const std::string& bridge, const std::string& port);
std::vector<std::string> bridge_ports(const std::string& bridge);
struct Address { std::string name, ip; int index; };
std::vector<Address> addresses();
std::string default_route(std::string* interface = nullptr);
} // namespace iface

} // namespace netd
