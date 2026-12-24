#ifndef EV3_MENU_SETTINGS_SCREEN_HPP
#define EV3_MENU_SETTINGS_SCREEN_HPP

#include "ListScreen.hpp"
#include <chrono>
#include <string>
#include <vector>

namespace ev3menu {

struct MenuConfig;
// These settings are lost with the power, so the menu also applies them at the start.
void apply_audio_led(const MenuConfig& config);
void apply_governor(const std::string& governor);

/**
 * @brief Top-level Settings menu (Display Sleep, Invert Colors, Audio & LED,
 *        Power & CPU, Storage, System Info, Reset Defaults).
 */
class SettingsScreen : public ListScreen {
public:
    SettingsScreen();


    static std::string& battery_unit();

private:
    void rebuild_items();
};

/**
 * @brief Audio volume/key-click & brick status LED color/trigger screen.
 */
class AudioLedScreen : public ListScreen {
public:
    AudioLedScreen();
};

/**
 * @brief Power, battery telemetry (%, V, mA, temp) and CPU governor screen.
 */
class PowerCpuScreen : public ListScreen {
public:
    PowerCpuScreen();

    void on_tick() override;
    bool needs_periodic_redraw() const override { return true; }

private:
    void refresh_items();

    std::chrono::steady_clock::time_point last_refresh_;
};

/**
 * @brief Storage usage & maintenance screen.
 */
class StorageScreen : public ListScreen {
public:
    StorageScreen();

private:
    void refresh_items();
};

/**
 * @brief System info (kernel, arch, SoC, memory, uptime, lsmod, dmesg) screen.
 */
class SystemInfoScreen : public ListScreen {
public:
    SystemInfoScreen();

    void on_tick() override;
    bool needs_periodic_redraw() const override { return true; }

private:
    void refresh_items();
    std::vector<std::string> read_dmesg_lines() const;

    std::chrono::steady_clock::time_point last_refresh_;
};

/**
 * @brief Loaded kernel modules (/proc/modules) viewer & actions.
 */
class KernelModulesScreen : public ListScreen {
public:
    KernelModulesScreen();

private:
    void refresh_items();
};

} // namespace ev3menu

#endif // EV3_MENU_SETTINGS_SCREEN_HPP
