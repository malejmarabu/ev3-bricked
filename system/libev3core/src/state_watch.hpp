#ifndef EV3_STATE_WATCH_HPP
#define EV3_STATE_WATCH_HPP

#include "ev3/fastio.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <poll.h>

namespace ev3 {

// Sleeps until the kernel reports a change of a sysfs attribute (POLLPRI)
// instead of reading it again and again.
//
// The kernel remembers per open file which change was already seen, so every
// watcher opens the attribute for itself. Reading marks the change as seen:
// always read first and then wait().
class StateWatch {
public:
    // Upper limit for one sleep. Drivers for third-party motor controllers may
    // not report every change, and a removed device does not wake us up.
    static constexpr std::chrono::milliseconds kMaxSleep{100};

    bool open(const fastio::FileDescriptor& attribute) noexcept {
        char path[32];
        std::snprintf(path, sizeof(path), "/proc/self/fd/%d", attribute.get());
        if (attribute.is_alive() && fd_.open(path, O_RDONLY)) return true;
        fastio::last_error = ENODEV;
        return false;
    }

    const fastio::FileDescriptor& attribute() const noexcept { return fd_; }

    void wait(std::chrono::milliseconds timeout) const noexcept {
        struct pollfd pfd{fd_.get(), POLLPRI, 0};
        const auto ms = std::clamp(timeout, std::chrono::milliseconds{1}, kMaxSleep);
        ::poll(&pfd, 1, static_cast<int>(ms.count()));
    }

private:
    fastio::FileDescriptor fd_;
};

} // namespace ev3

#endif // EV3_STATE_WATCH_HPP
