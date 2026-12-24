#ifndef EV3_MENU_HARDWARE_SCREEN_HPP
#define EV3_MENU_HARDWARE_SCREEN_HPP

#include "ListScreen.hpp"
#include "ev3/motor.hpp"
#include "ev3/sensor.hpp"
#include <array>
#include <chrono>
#include <memory>
#include <string>

namespace ev3menu {

/**
 * @brief Port View screen displaying live motor tacho angles (A..D),
 *        sensor readings (S1..S4), continuous jog while holding Left/Right,
 *        and reset tacho on Enter.
 */
class HardwareScreen : public ListScreen {
public:
    HardwareScreen();
    ~HardwareScreen() override;

    void on_tick() override;
    bool on_key(Key key) override;
    bool on_key_hold(Key key, int hold_ms) override;
    bool on_key_release(Key key) override;
    bool needs_periodic_redraw() const override { return true; }

private:
    void probe_ports();
    void refresh_items();
    void stop_active_jog();

    std::string format_motor_label(int idx) const;
    std::string format_motor_value(int idx) const;
    std::string format_sensor_label(int idx) const;
    std::string format_sensor_value(int idx) const;

    std::array<std::unique_ptr<ev3::Motor>, 4> motors_;
    std::array<std::unique_ptr<ev3::Sensor>, 4> sensors_;
    std::array<int32_t, 4> gyro_offsets_{0, 0, 0, 0};
    std::chrono::steady_clock::time_point last_probe_;
    std::chrono::steady_clock::time_point last_refresh_;

    int active_jog_motor_{-1};
    std::chrono::steady_clock::time_point last_jog_time_;

    // Enter hold state for mode selection modal (600ms hold)
    bool enter_held_{false};
    int enter_sensor_idx_{-1};
    std::chrono::steady_clock::time_point enter_press_time_{};
    std::chrono::steady_clock::time_point last_enter_tick_{};
};

} // namespace ev3menu

#endif // EV3_MENU_HARDWARE_SCREEN_HPP
