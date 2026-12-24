#ifndef EV3_DEVICE_HPP
#define EV3_DEVICE_HPP

// Common part of motors, sensors and ports.

#include "fastio.hpp"
#include "types.hpp"
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace ev3 {

namespace detail {

struct Error {
    int code{0}; // errno
    const char* device{""};
    int port{-1};
    std::string text{}; // instead of the code
};
Error& error() noexcept;

} // namespace detail

/// What motors, sensors and ports have in common.
///
/// All functions can be called from more threads. A device that was unplugged works again
/// after it is plugged in.
class Device {
public:
    virtual ~Device() = default;
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    Device(Device&&) noexcept = default;
    Device& operator=(Device&&) noexcept = default;

    /// The socket of the device.
    Port port() const noexcept { return port_; }
    /// False when nothing is connected.
    bool is_connected() const;
    /// Name of the driver, e.g. "lego-ev3-l-motor".
    std::string name() const;

protected:
    struct Attribute {
        const char* name;
        int flags;
    };
    // kind is the name for error messages, class_name the directory in /sys/class.
    Device(const char* kind, const char* class_name, Port port, std::span<const Attribute> attributes) noexcept
        : kind_(kind), class_(class_name), attributes_(attributes), port_(port) {}

    // The device was found, maybe another one than before.
    virtual void opened() const {}

    // The files stay open, so a reading is a single system call. Only with the lock.
    const fastio::FileDescriptor& file(size_t attribute) const noexcept { return files_[attribute]; }
    std::string text(size_t attribute) const;
    int32_t number(size_t attribute) const noexcept;

    // Calls f with the lock of the port. When the device was unplugged and is back, f is
    // called once more. Reports the error of the last access, see last_error().
    template <typename F>
    auto use(F f) const {
        std::lock_guard lock(mutex());
        std::invoke_result_t<F> result{};
        fastio::last_error = 0;
        if (!files_.empty()) result = f();
        else fastio::last_error = ENODEV;
        if (is_lost()) {
            if (open()) {
                fastio::last_error = 0;
                result = f();
            } else {
                fastio::last_error = ENODEV;
            }
        }
        report();
        return result;
    }

private:
    static bool is_lost() noexcept { return fastio::last_error == ENODEV || fastio::last_error == ENXIO; }
    bool open() const; // looks for the device and opens its files
    std::mutex& mutex() const noexcept;
    void report() const noexcept;

    const char* kind_;
    const char* class_;
    std::span<const Attribute> attributes_;
    Port port_;
    mutable std::vector<fastio::FileDescriptor> files_;
    mutable std::string name_;
};

} // namespace ev3

#endif // EV3_DEVICE_HPP
