#ifndef EV3_SENSOR_HPP
#define EV3_SENSOR_HPP

#include "device.hpp"
#include <optional>
#include <vector>

namespace ev3 {

/// Any sensor. The classes below are easier for the common ones: every reading switches the
/// sensor to the mode that it needs, which takes about 0.2 s when the mode changes.
///
/// A reading returns 0 when the sensor is not connected, see last_error().
class Sensor : public Device {
public:
    /// Waits for a sensor that is plugged in but not ready yet, e.g. right after the start.
    explicit Sensor(Port port, Milliseconds wait = Milliseconds(5000));

    /// Name of the mode, e.g. "COL-REFLECT".
    std::string mode() const;
    /// Switches to one of modes().
    bool set_mode(std::string_view name);
    /// Names of all modes.
    std::vector<std::string> modes() const;
    /// Sends a command of the driver, e.g. a calibration.
    bool command(std::string_view name);

    /// One value of the mode as a whole number.
    int32_t value(int index = 0) const;
    /// All values of the mode.
    std::vector<int32_t> values() const;
    /// One value with its decimal places, in units().
    float float_value(int index = 0) const;
    /// Unit of the values, e.g. "cm". Empty when there is none.
    std::string units() const;

protected:
    // Reads in the mode. Nobody can change it meanwhile.
    template <typename F>
    auto in_mode(std::string_view mode, F f) const {
        return use([&] { return select(mode) ? f() : decltype(f()){}; });
    }
    int32_t value_in(std::string_view mode, int index = 0) const;
    float float_in(std::string_view mode) const;

    // Only with the lock
    bool select(std::string_view mode) const;
    int32_t raw(int index) const noexcept;
    float scaled(int index) const noexcept;
};

/// Touch sensor of the EV3 or NXT.
class TouchSensor : public Sensor {
public:
    using Sensor::Sensor;
    /// Is the button pressed?
    bool is_pressed() const;
};

/// Color sensor of the EV3.
class ColorSensor : public Sensor {
public:
    using Sensor::Sensor;
    /// Light of the three colors, 0 to 1020.
    struct Rgb {
        int32_t red, green, blue;
    };

    /// Color of the surface.
    Color color() const;
    /// Reflected light, 0 to 100 %.
    int32_t reflected() const;
    /// Light of the surroundings, 0 to 100 %.
    int32_t ambient() const;
    /// Red, green and blue, 0 to 1020.
    Rgb rgb() const;
};

/// Ultrasonic sensor of the EV3 or NXT.
class UltrasonicSensor : public Sensor {
public:
    using Sensor::Sensor;
    /// Millimetres, 2550 if there is nothing.
    int32_t distance() const;
    /// Is another ultrasonic sensor working near?
    bool is_other_sensor_present() const;
};

/// Gyroscope of the EV3.
class GyroSensor : public Sensor {
public:
    using Sensor::Sensor;
    /// Degrees since reset().
    int32_t angle() const;
    /// Degrees per second.
    int32_t rate() const;
    /// Sets the angle to zero. The robot must not move.
    bool reset();
};

/// Infrared sensor of the EV3 and its remote control. Channels are 1 to 4.
class InfraredSensor : public Sensor {
public:
    using Sensor::Sensor;
    /// Position of the beacon.
    struct Beacon {
        int32_t heading;  ///< -25 (left) to 25 (right)
        int32_t distance; ///< 0 to 100 %
    };

    /// Distance of an obstacle, 0 to 100 %. 100 is about 70 cm.
    int32_t proximity() const;
    /// Position of the beacon, nothing when it is not seen.
    std::optional<Beacon> beacon(int channel = 1) const;
    /// Pressed button of the remote control: 0 none, 1 red up, 2 red down, 3 blue up, 4 blue
    /// down, 5 to 8, 10 and 11 two at once, 9 beacon.
    int32_t button(int channel = 1) const;
};

/// Light sensor of the NXT.
class LightSensor : public Sensor {
public:
    using Sensor::Sensor;
    /// Reflected light, 0 to 100 %.
    float reflected() const;
    /// Light of the surroundings, 0 to 100 %.
    float ambient() const;
};

/// Sound sensor of the NXT.
class SoundSensor : public Sensor {
public:
    using Sensor::Sensor;
    /// Loudness, 0 to 100 %.
    float level() const;
};

} // namespace ev3

#endif // EV3_SENSOR_HPP
