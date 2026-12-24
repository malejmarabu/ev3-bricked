#include "screens/HardwareScreen.hpp"
#include "ScreenManager.hpp"
#include <cmath>
#include <cstdio>
#include <thread>

namespace ev3menu {

namespace {

constexpr ev3::Port kOutputPorts[4] = {
    ev3::Port::A, ev3::Port::B, ev3::Port::C, ev3::Port::D
};
constexpr ev3::Port kInputPorts[4] = {
    ev3::Port::S1, ev3::Port::S2, ev3::Port::S3, ev3::Port::S4
};

const char* color_name(int32_t c) {
    switch (c) {
        case 1: return "Black";
        case 2: return "Blue";
        case 3: return "Green";
        case 4: return "Yellow";
        case 5: return "Red";
        case 6: return "White";
        case 7: return "Brown";
        default: return "None";
    }
}

// Convert internal kernel mode name (e.g. COL-COLOR) to friendly UI display
std::string friendly_mode_name(std::string_view m) {
    if (m == "COL-COLOR")   return "Color";
    if (m == "COL-REFLECT") return "Reflect";
    if (m == "COL-AMBIENT") return "Ambient";
    if (m == "RGB-RAW")     return "RGB Raw";

    if (m == "US-DIST-CM" || m == "DIST-CM") return "Dist cm";
    if (m == "US-DIST-IN" || m == "DIST-IN") return "Dist in";
    if (m == "US-LISTEN"  || m == "LISTEN")  return "Listen";
    if (m == "US-SI-CM"   || m == "SI-CM")   return "SI cm";

    if (m == "GYRO-ANG")  return "Angle";
    if (m == "GYRO-RATE") return "Rate";
    if (m == "GYRO-G&A")  return "Ang+Rate";

    if (m == "IR-PROX")   return "Proximity";
    if (m == "IR-SEEK")   return "Seeker";
    if (m == "IR-REMOTE") return "Remote";

    if (m == "TOUCH")     return "Touch";

    return std::string(m);
}

// Convert friendly UI mode display back to kernel driver mode name
std::string kernel_mode_from_friendly(const std::string& friendly, const std::vector<std::string>& raw_modes) {
    for (const auto& rm : raw_modes) {
        if (friendly_mode_name(rm) == friendly) {
            return rm;
        }
    }
    return friendly;
}

} // namespace

HardwareScreen::HardwareScreen()
    : ListScreen("Port View", false),
      last_probe_(std::chrono::steady_clock::now()),
      last_refresh_(last_probe_),
      last_jog_time_(last_probe_) {
    probe_ports();
    refresh_items();
}

HardwareScreen::~HardwareScreen() {
    stop_active_jog();
}

void HardwareScreen::stop_active_jog() {
    if (active_jog_motor_ >= 0 && active_jog_motor_ < 4) {
        if (motors_[active_jog_motor_] && motors_[active_jog_motor_]->is_connected()) {
            motors_[active_jog_motor_]->stop(ev3::Stop::Brake);
        }
        active_jog_motor_ = -1;
    }
}

void HardwareScreen::probe_ports() {
    for (int i = 0; i < 4; ++i) {
        motors_[i] = std::make_unique<ev3::Motor>(kOutputPorts[i]);
        sensors_[i] = std::make_unique<ev3::Sensor>(kInputPorts[i], ev3::Milliseconds(0));
    }
}

std::string HardwareScreen::format_motor_label(int idx) const {
    const char* names[4] = {"A", "B", "C", "D"};
    std::string port_name = names[idx];
    const auto& m = motors_[idx];
    if (!m || !m->is_connected()) {
        return port_name + " \xC2\xB7 None";
    }
    const std::string drv = m->name();
    if (drv == "lego-ev3-m-motor" || drv.find("medium") != std::string_view::npos || drv.find("-m-") != std::string_view::npos) {
        return port_name + " \xC2\xB7 M-Mot";
    }
    if (drv == "lego-nxt-motor") {
        return port_name + " \xC2\xB7 NXT-M";
    }
    return port_name + " \xC2\xB7 L-Mot";
}

std::string HardwareScreen::format_motor_value(int idx) const {
    const auto& m = motors_[idx];
    if (!m || !m->is_connected()) {
        return "--";
    }
    int32_t pos = m->position();
    return std::to_string(pos) + "\xC2\xB0";
}

std::string HardwareScreen::format_sensor_label(int idx) const {
    const char* names[4] = {"S1", "S2", "S3", "S4"};
    std::string port_name = names[idx];
    const auto& s = sensors_[idx];
    if (!s || !s->is_connected()) {
        return port_name + ": None";
    }
    const std::string drv = s->name();
    const std::string cur_mode = s->mode();
    std::string mode_str = friendly_mode_name(cur_mode);

    if (drv == "lego-ev3-touch" || drv.find("touch") != std::string_view::npos) return port_name + ": Touch";
    if (drv == "lego-ev3-us" || drv.find("us") != std::string_view::npos)       return port_name + ": US (" + mode_str + ")";
    if (drv == "lego-ev3-color" || drv.find("color") != std::string_view::npos) return port_name + ": Col (" + mode_str + ")";
    if (drv == "lego-ev3-gyro" || drv.find("gyro") != std::string_view::npos)   return port_name + ": Gyro (" + mode_str + ")";
    if (drv == "lego-ev3-ir" || drv.find("ir") != std::string_view::npos)       return port_name + ": IR (" + mode_str + ")";
    return port_name + ": " + mode_str;
}

std::string HardwareScreen::format_sensor_value(int idx) const {
    const auto& s = sensors_[idx];
    if (!s || !s->is_connected()) {
        return "--";
    }
    const std::string drv = s->name();
    const std::string mode = s->mode();

    // 1. Touch sensor
    if (drv.find("touch") != std::string_view::npos) {
        return s->value(0) != 0 ? "Pressed" : "Released";
    }

    // 2. Ultrasonic sensor
    if (drv.find("us") != std::string_view::npos) {
        if (mode.find("LISTEN") != std::string::npos) return s->value(0) != 0 ? "Detected" : "Silent";
        return std::to_string(static_cast<int>(s->float_value(0))) + " " + s->units();
    }

    // 3. Color sensor
    if (drv.find("color") != std::string_view::npos) {
        if (mode == "COL-COLOR") {
            return color_name(s->value(0));
        }
        if (mode == "COL-REFLECT" || mode == "COL-AMBIENT") {
            return std::to_string(s->value(0)) + "%";
        }
        if (mode == "RGB-RAW") {
            return std::to_string(s->value(0)) + "," + std::to_string(s->value(1)) + "," + std::to_string(s->value(2));
        }
        return std::to_string(s->value(0)) + "%";
    }

    // 4. Gyro sensor
    if (drv.find("gyro") != std::string_view::npos) {
        if (mode == "GYRO-ANG") {
            int32_t val = s->value(0) - gyro_offsets_[idx];
            return std::to_string(val) + "\xC2\xB0";
        }
        if (mode == "GYRO-RATE") {
            return std::to_string(s->value(0)) + "\xC2\xB0/s";
        }
        if (mode == "GYRO-G&A") {
            int32_t ang = s->value(0) - gyro_offsets_[idx];
            int32_t rate = s->value(1);
            return std::to_string(ang) + "\xC2\xB0 " + std::to_string(rate) + "\xC2\xB0/s";
        }
        int32_t val = s->value(0) - gyro_offsets_[idx];
        return std::to_string(val) + "\xC2\xB0";
    }

    // 5. Infrared sensor
    if (drv.find("ir") != std::string_view::npos) {
        if (mode == "IR-PROX") {
            return std::to_string(s->value(0)) + "%";
        }
        if (mode == "IR-SEEK") {
            int32_t heading = s->value(0);
            int32_t dist = s->value(1);
            return std::to_string(heading) + "\xC2\xB0 " + std::to_string(dist) + "%";
        }
        if (mode == "IR-REMOTE") {
            return "Btn " + std::to_string(s->value(0));
        }
    }

    // Generic fallback with units
    std::string u = s->units();
    return std::to_string(s->value(0)) + (u.empty() ? "" : (" " + u));
}

void HardwareScreen::refresh_items() {
    std::vector<MenuItem> list;
    list.reserve(8);

    // Motor items: A, B, C, D (clicking Enter resets tacho/zero position)
    for (int i = 0; i < 4; ++i) {
        auto item = MenuItem::Action(
            format_motor_label(i),
            [this, i]() {
                if (motors_[i] && motors_[i]->is_connected()) {
                    motors_[i]->reset_position(0);
                    const char* names[4] = {"A", "B", "C", "D"};
                    ScreenManager::instance().toast(std::string(names[i]) + " reset to 0\xC2\xB0");
                    refresh_items();
                }
            },
            "chip",
            format_motor_value(i)
        );
        list.push_back(std::move(item));
    }

    // Sensor items: S1, S2, S3, S4 (clicking resets gyro or calibrates if supported)
    for (int i = 0; i < 4; ++i) {
        auto item = MenuItem::Action(
            format_sensor_label(i),
            [this, i]() {
                if (sensors_[i] && sensors_[i]->is_connected()) {
                    const std::string drv = sensors_[i]->name();
                    const char* names[4] = {"S1", "S2", "S3", "S4"};
                    if (drv.find("gyro") != std::string_view::npos) {
                        // Official hardware calibration & zeroing in background thread so UI never blocks
                        ev3::Port p = kInputPorts[i];
                        gyro_offsets_[i] = 0;
                        ScreenManager::instance().toast(std::string(names[i]) + " Calibrating...");
                        std::thread([p]() {
                            ev3::Sensor s(p);
                            if (s.is_connected()) {
                                s.set_mode("GYRO-RATE");
                                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                                s.set_mode("GYRO-ANG");
                            }
                        }).detach();
                        refresh_items();
                    }
                }
            },
            "info",
            format_sensor_value(i)
        );
        list.push_back(std::move(item));
    }

    set_items(std::move(list));
}

bool HardwareScreen::on_key(Key key) {
    if (selected_idx_ >= 0 && selected_idx_ < 4) {
        int m_idx = selected_idx_;
        if (motors_[m_idx] && motors_[m_idx]->is_connected()) {
            if (key == Key::Left) {
                // Continuous jog counter-clockwise while key is held / repeated
                active_jog_motor_ = m_idx;
                last_jog_time_ = std::chrono::steady_clock::now();
                motors_[m_idx]->run_direct(-35);
                refresh_items();
                return true;
            }
            if (key == Key::Right) {
                // Continuous jog clockwise while key is held / repeated
                active_jog_motor_ = m_idx;
                last_jog_time_ = std::chrono::steady_clock::now();
                motors_[m_idx]->run_direct(35);
                refresh_items();
                return true;
            }
        }
    }

    // Sensor item (idx 4..7): defer Enter to release (short tap) or 500ms hold (mode modal)
    if (selected_idx_ >= 4 && selected_idx_ < 8) {
        int s_idx = selected_idx_ - 4;
        if (key == Key::Enter) {
            enter_held_ = true;
            enter_sensor_idx_ = s_idx;
            enter_press_time_ = std::chrono::steady_clock::now();
            last_enter_tick_ = enter_press_time_;
            return true;
        }
    }

    // When moving away to other items or pressing Escape/Up/Down, stop any jogging motor or enter hold
    if (key == Key::Up || key == Key::Down || key == Key::Escape) {
        stop_active_jog();
        enter_held_ = false;
        enter_sensor_idx_ = -1;
    }
    return ListScreen::on_key(key);
}

bool HardwareScreen::on_key_hold(Key key, int hold_ms) {
    if (key != Key::Enter || !enter_held_ || enter_sensor_idx_ < 0 || enter_sensor_idx_ >= 4) {
        return false;
    }
    if (hold_ms < 500) {
        return false;
    }

    int s_idx = enter_sensor_idx_;
    enter_held_ = false;
    enter_sensor_idx_ = -1;
    ScreenManager::instance().consume_held_key();

    if (sensors_[s_idx] && sensors_[s_idx]->is_connected()) {
        std::vector<std::string> raw_modes;
        std::vector<std::string> friendly_modes;
        for (const auto& m : sensors_[s_idx]->modes()) {
            // Calibration modes (e.g. GYRO-CAL, COL-CAL, IR-CAL) are not for everybody
            if (m.find("CAL") != std::string::npos) continue;
            raw_modes.push_back(m);
            friendly_modes.push_back(friendly_mode_name(m));
        }
        if (!friendly_modes.empty()) {
            static std::string cur_choice;
            static std::vector<std::string> saved_raw_modes;
            saved_raw_modes = raw_modes;
            cur_choice = friendly_mode_name(sensors_[s_idx]->mode());
            ScreenManager::instance().open_choice_modal(
                &cur_choice,
                friendly_modes,
                [this, s_idx]() {
                    if (sensors_[s_idx] && sensors_[s_idx]->is_connected()) {
                        std::string k_mode = kernel_mode_from_friendly(cur_choice, saved_raw_modes);
                        sensors_[s_idx]->set_mode(k_mode);
                        ScreenManager::instance().toast("Mode: " + cur_choice);
                        refresh_items();
                    }
                }
            );
            ScreenManager::instance().set_choice_modal_ignore_first_enter(true);
            return true;
        }
    }
    return false;
}

bool HardwareScreen::on_key_release(Key key) {
    if (key == Key::Left || key == Key::Right) {
        if (active_jog_motor_ >= 0) {
            stop_active_jog();
            return true;
        }
    }
    if (key == Key::Enter && enter_held_) {
        enter_held_ = false;
        enter_sensor_idx_ = -1;
        return ListScreen::on_key(Key::Enter);
    }
    return false;
}

void HardwareScreen::on_tick() {
    auto now = std::chrono::steady_clock::now();

    // Check enter hold auto-cancel only if key-release was missed for >1.5s
    if (enter_held_) {
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - enter_press_time_).count() > 1500) {
            enter_held_ = false;
            enter_sensor_idx_ = -1;
        }
    }

    // If a motor was jogging and no jog key repeat arrived within 250ms, stop it
    if (active_jog_motor_ >= 0) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_jog_time_).count();
        if (elapsed > 250) {
            stop_active_jog();
        }
    }

    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_probe_).count() >= 1200) {
        probe_ports();
        last_probe_ = now;
    }
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_refresh_).count() >= 200) {
        refresh_items();
        last_refresh_ = now;
    }
}

} // namespace ev3menu
