#ifndef EV3_PORT_HPP
#define EV3_PORT_HPP

#include "device.hpp"
#include <vector>

namespace ev3 {

/// The socket itself. Needed only for devices that the brick does not recognize.
class DevicePort : public Device {
public:
    explicit DevicePort(Port port);

    /// What is plugged in, e.g. "ev3-uart" or "no-sensor".
    std::string status() const;
    /// Type of the connection, usually "auto".
    std::string mode() const;
    /// Chooses the type of the connection, one of modes().
    bool set_mode(std::string_view name);
    /// All types of connections.
    std::vector<std::string> modes() const;
    /// Loads a driver for the device, e.g. "lego-nxt-light".
    bool set_device(std::string_view name);
};

} // namespace ev3

#endif // EV3_PORT_HPP
