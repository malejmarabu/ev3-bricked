#ifndef EV3_UI_HPP
#define EV3_UI_HPP

#include "types.hpp"
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace ev3 {

/// Lights under the buttons.
class Leds {
public:
    /// Both lights.
    static void set(LedColor both) { set(both, both); }
    /// The left and the right light.
    static void set(LedColor left, LedColor right);
    /// Turns the lights off.
    static void off() { set(LedColor::Off); }
    /// The system controls the lights, e.g. "heartbeat". "none" ends it.
    static void set_trigger(std::string_view name);
};

/// Buttons of the brick.
class Buttons {
public:
    /// The pressed buttons.
    static std::vector<Button> pressed();
    /// Is the button pressed?
    static bool is_pressed(Button button) { return mask() >> static_cast<int>(button) & 1; }
    /// Waits for the next press, nothing when the time is up (0 = no limit).
    static std::optional<Button> wait(int32_t timeout_ms = 0);
    /// Calls callback(button, pressed) from another thread.
    static void on_event(std::function<void(Button, bool)> callback);

    // The pressed buttons as bits
    static unsigned mask();
    // Waits for the next press or release. A thread gets all events since its first call.
    static std::optional<Button> wait_event(bool& pressed, int32_t timeout_ms = 0);
};

/// Battery of the brick.
class Battery {
public:
    /// Voltage in millivolts.
    static int32_t voltage_mv();
    /// Current in milliamperes.
    static int32_t current_ma();
    /// Charge estimated from the voltage, 0 to 100 %.
    static int32_t percentage();
    /// Is it the rechargeable battery of LEGO?
    static bool is_rechargeable();
};

/// The brick itself.
class Board {
public:
    /// Name of the hardware.
    static std::string model();
    /// Revision of the hardware.
    static std::string hw_rev();
    /// Serial number, which is also the address of Bluetooth.
    static std::string serial_num();
};

} // namespace ev3

#endif // EV3_UI_HPP
