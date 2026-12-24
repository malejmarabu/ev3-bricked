#include "ev3/device.hpp"

#include <array>
#include <cstring>
#include <dirent.h>

#ifndef EV3_SYS_CLASS // tests on a computer have their own motors
#define EV3_SYS_CLASS "/sys/class/"
#endif

namespace ev3 {

namespace {

constexpr std::array<std::string_view, 8> kAddress = {"in1", "in2", "in3", "in4", "outA", "outB", "outC", "outD"};

// The address is like "ev3-ports:in1", for a sensor on the I2C bus "ev3-ports:in1:i2c1".
// Only the sockets themselves must end with the name (exact).
bool is_at_port(std::string_view address, Port port, bool exact) {
    const std::string_view name = kAddress[static_cast<size_t>(port)];
    const size_t at = address.find(name);
    if (at == std::string_view::npos || (at > 0 && address[at - 1] != ':')) return false;
    const size_t end = at + name.size();
    return end == address.size() || (!exact && address[end] == ':');
}

} // namespace

detail::Error& detail::error() noexcept {
    static thread_local Error e;
    return e;
}

std::string last_error() {
    const detail::Error& e = detail::error();
    if (e.code == 0) return {};
    if (!e.text.empty()) return e.text;
    std::string text = e.device;
    if (e.port >= 0) {
        text += ' ';
        text += static_cast<char>(e.port < 4 ? '1' + e.port : 'A' + e.port - 4);
    }
    switch (e.code) {
        case ENODEV: case ENXIO: return text + " is not connected";
        case EINVAL: case EOPNOTSUPP: return text + ": this port, mode or value is not possible";
        default: return text + ": " + std::strerror(e.code);
    }
}

bool Device::open() const {
    files_.clear();
    name_.clear();
    if (static_cast<size_t>(port_) >= kAddress.size()) return false;
    const std::string root = std::string(EV3_SYS_CLASS) + class_ + '/';
    DIR* dir = ::opendir(root.c_str());
    if (!dir) return false;
    const bool exact = std::strcmp(class_, "lego-port") == 0;
    while (const dirent* entry = ::readdir(dir)) {
        if (entry->d_name[0] == '.') continue;
        const std::string path = root + entry->d_name + '/';
        const auto read = [&](const char* attribute) {
            char buffer[64] = "";
            fastio::FileDescriptor((path + attribute).c_str(), O_RDONLY).read_str(buffer, sizeof(buffer));
            return std::string(buffer);
        };
        if (!is_at_port(read("address"), port_, exact)) continue;
        name_ = read("driver_name");
        files_.reserve(attributes_.size());
        for (const auto& a : attributes_) files_.emplace_back((path + a.name).c_str(), a.flags);
        break;
    }
    ::closedir(dir);
    if (files_.empty()) return false;
    opened();
    return true;
}

bool Device::is_connected() const {
    std::lock_guard lock(mutex());
    const bool connected = (!files_.empty() && files_.front().is_alive()) || open();
    fastio::last_error = 0;
    report();
    return connected;
}

std::string Device::name() const {
    return use([&] {
        if (!files_.front().is_alive()) fastio::last_error = ENODEV;
        return name_;
    });
}

std::string Device::text(size_t attribute) const {
    char buffer[512];
    return files_[attribute].read_str(buffer, sizeof(buffer)) > 0 ? buffer : "";
}

int32_t Device::number(size_t attribute) const noexcept {
    int32_t value = 0;
    files_[attribute].read_int(value);
    return value;
}

std::mutex& Device::mutex() const noexcept {
    // For the port, because a program may have more objects for one motor and the writes of
    // one command belong together.
    static std::mutex all[3][8];
    const int group = class_[0] == 't' ? 0 : class_[5] == 's' ? 1 : 2; // tacho-motor, lego-sensor, lego-port
    return all[group][static_cast<size_t>(port_) % 8];
}

void Device::report() const noexcept {
    detail::Error& e = detail::error();
    e.code = fastio::last_error;
    e.device = kind_;
    e.port = static_cast<int>(port_);
    e.text.clear();
}

} // namespace ev3
