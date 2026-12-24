#include "ScreenManager.hpp"
#include "Canvas.hpp"
#include "NetMonitor.hpp"
#include "screens/HomeScreen.hpp"
#include "screens/SettingsScreen.hpp"
#include "ev3/display.hpp"
#include "ev3/ui.hpp"
#include "ev3/sound.hpp"
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <chrono>
#include <thread>
#include <csignal>
#include <atomic>
#include <mutex>
#include <algorithm>
#include <condition_variable>
#include <utility>

namespace {
    std::atomic<bool> g_running{true};

    // Wakes the main loop. A press that ended while the loop was busy stays in the mask.
    std::mutex g_wake_mutex;
    std::condition_variable g_wake;
    unsigned g_pressed{0};
    bool g_changed{false};

    void on_button(ev3::Button button, bool pressed) {
        std::lock_guard lock(g_wake_mutex);
        if (pressed) g_pressed |= 1u << static_cast<int>(button);
        g_changed = true;
        g_wake.notify_one();
    }

    unsigned take_pressed() {
        std::lock_guard lock(g_wake_mutex);
        return std::exchange(g_pressed, 0u);
    }

    void wait_for_button(std::chrono::milliseconds timeout) {
        std::unique_lock lock(g_wake_mutex);
        g_wake.wait_for(lock, timeout, [] { return g_changed; });
        g_changed = false;
    }

    void sigint_handler(int) {
        g_running = false;
    }

    ev3menu::Key map_button_to_key(ev3::Button btn) {
        switch (btn) {
            case ev3::Button::Up:     return ev3menu::Key::Up;
            case ev3::Button::Down:   return ev3menu::Key::Down;
            case ev3::Button::Left:   return ev3menu::Key::Left;
            case ev3::Button::Right:  return ev3menu::Key::Right;
            case ev3::Button::Enter:  return ev3menu::Key::Enter;
            case ev3::Button::Back:   return ev3menu::Key::Escape;
            default:                  return ev3menu::Key::None;
        }
    }
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    std::signal(SIGINT, sigint_handler);
    std::signal(SIGTERM, sigint_handler);

    std::cout << "[ev3menu] Starting Modern C++ EV3 Menu (v7)..." << std::endl;

    { std::ofstream loaded("/var/run/boot_progress"); } // for the progress bar of the start

    // 1. Initialize Display & UI hardware from libev3core
    ev3::Display::is_available(); // clears the screen

    ev3menu::Canvas canvas;
    auto& sm = ev3menu::ScreenManager::instance();

    // Push Root HomeScreen
    sm.push_screen(std::make_unique<ev3menu::HomeScreen>());

    // Handshake with boot splash:
    // Signal PID 1 that menu is loaded in memory and ready
    { std::ofstream ready("/var/run/menu_ready"); }

    const bool first_start = ::access("/var/run/bootlock_done", F_OK) != 0; // see ev3_init.c

    // The animation closes in 0.4 s. The services are starting in the meantime.
    for (int i = 0; i < 400 && ::access("/var/run/boot_anim.lock", F_OK) == 0 && g_running.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));

    sm.draw(canvas);
    ev3::Display::show(canvas.buffer());
    canvas.clear_dirty();
    if (first_start) {
        timespec t{};
        clock_gettime(CLOCK_MONOTONIC, &t);
        std::ofstream("/var/run/boot_times", std::ios::app)
            << std::fixed << std::setprecision(2) << std::setw(6)
            << static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) / 1e9 << " s  menu on the display\n";
    }

    ev3menu::apply_audio_led(sm.config());
    ev3menu::apply_governor(sm.config().gov);
    ev3::Sound::play_tone(440, 100, -1, false);
    ev3::Buttons::on_event(on_button);

    sm.set_last_fb_hash(ev3menu::ScreenManager::read_fb0_hash());

    auto last_tick = std::chrono::steady_clock::now();
    auto last_user_activity = std::chrono::steady_clock::now();
    bool is_sleeping = false;

    // Helper to parse config sleep duration in seconds (0 = disabled)
    auto get_sleep_seconds = [](const std::string& s) -> int {
        if (s == "30 s") return 30;
        if (s == "1 min") return 60;
        if (s == "5 min") return 300;
        return 0; // "Never" or unknown
    };

    // Helper to parse config auto_off duration in seconds (0 = disabled)
    auto get_auto_off_seconds = [](const std::string& s) -> int {
        if (s == "15 min") return 15 * 60;
        if (s == "30 min") return 30 * 60;
        if (s == "1 hr") return 60 * 60;
        return 0; // "Never" or unknown
    };

    // Key auto-repeat state machine
    unsigned last_mask = 0;
    ev3menu::Key held_key = ev3menu::Key::None;
    auto press_start_time = std::chrono::steady_clock::now();
    auto last_repeat_time = std::chrono::steady_clock::now();
    constexpr auto INITIAL_REPEAT_DELAY = std::chrono::milliseconds(400);
    constexpr auto REPEAT_INTERVAL = std::chrono::milliseconds(80);

    // Heartbeat for the PID 1 watchdog (WATCHDOG=1 in EV3BOOT.INI)
    auto last_heartbeat = std::chrono::steady_clock::time_point{};
    unsigned long heartbeat = 0;

    // Event & render loop (epoll-driven with periodic 200ms tick for live screens)
    while (g_running.load(std::memory_order_relaxed)) {
        auto now = std::chrono::steady_clock::now();

        if (now - last_heartbeat >= std::chrono::seconds(1)) {
            last_heartbeat = now;
            std::ofstream("/var/run/menu_heartbeat", std::ios::trunc) << ++heartbeat;
        }

        // 1. Non-blocking key press, hold & auto-repeat handling
        const unsigned mask = ev3::Buttons::mask() | take_pressed();
        if (mask != 0) {
            ev3menu::Key k = ev3menu::Key::None;
            for (int b = 0; b < 6 && k == ev3menu::Key::None; ++b)
                if (mask >> b & 1) k = map_button_to_key(static_cast<ev3::Button>(b));

            if (mask != last_mask) {
                if (held_key != ev3menu::Key::None && !sm.is_held_key_consumed()) {
                    if (sm.on_key_release(held_key)) {
                        canvas.mark_dirty();
                    }
                }
                // New key press
                last_mask = mask;
                held_key = k;
                press_start_time = now;
                last_repeat_time = now;
                last_user_activity = now;

                if (sm.is_held_key_consumed()) {
                    // Wait for all buttons to be released before accepting new presses
                    continue;
                }

                if (is_sleeping) {
                    // Wake up screen on any key press
                    is_sleeping = false;
                    canvas.mark_dirty();
                    // Do not process the wake-up key action to prevent unintended selections
                    continue;
                }

                if (k != ev3menu::Key::None) {
                    auto* scr_now = sm.current_screen();
                    bool prog_active = (scr_now && scr_now->is_running_program()) || sm.is_lcd_suspended();
                    if (sm.config().click && !prog_active) {
                        ev3::Sound::play_tone(1100, 25, -1, false);
                    }
                    sm.on_key(k);
                    canvas.mark_dirty();
                }
            } else if (held_key != ev3menu::Key::None) {
                last_user_activity = now;
                if (!is_sleeping && !sm.is_held_key_consumed()) {
                    auto hold_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - press_start_time).count();
                    if (sm.on_key_hold(held_key, static_cast<int>(hold_ms))) {
                        canvas.mark_dirty();
                    }
                    // Directional keys auto-repeat; Enter & Escape never auto-repeat as navigation taps
                    bool is_nav_dir = (held_key == ev3menu::Key::Up || held_key == ev3menu::Key::Down ||
                                       held_key == ev3menu::Key::Left || held_key == ev3menu::Key::Right);
                    if (is_nav_dir && !sm.is_held_key_consumed() &&
                        now - press_start_time >= INITIAL_REPEAT_DELAY &&
                        now - last_repeat_time >= REPEAT_INTERVAL) {
                        last_repeat_time = now;
                        sm.on_key(held_key);
                        canvas.mark_dirty();
                    }
                }
            }
        } else {
            // All keys released
            if (held_key != ev3menu::Key::None && !sm.is_held_key_consumed()) {
                if (sm.on_key_release(held_key)) {
                    canvas.mark_dirty();
                }
            }
            last_mask = 0;
            held_key = ev3menu::Key::None;
            sm.clear_held_key_consumed();
            // When Enter is released, modal can accept new Enter presses
            if (sm.is_choice_modal_open()) {
                sm.set_choice_modal_ignore_first_enter(false);
            }
        }

        auto* active_scr = sm.current_screen();
        int tick_ms = (active_scr && active_scr->needs_periodic_redraw()) ? 80 : 200;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_tick).count() >= tick_ms) {
            last_tick = now;

            // Inactivity checks: Sleep and Auto Poweroff
            auto* cur_scr = sm.current_screen();
            bool prog_running = cur_scr && cur_scr->is_running_program();
            if (prog_running) {
                last_user_activity = now;
            }
            ev3menu::NetMonitor::instance().set_relaxed(prog_running || is_sleeping);
            auto idle_sec = std::chrono::duration_cast<std::chrono::seconds>(now - last_user_activity).count();

            // Auto poweroff check (never trigger while a program or graphics app is running)
            int auto_off_sec = get_auto_off_seconds(sm.config().auto_off);
            if (auto_off_sec > 0 && idle_sec >= auto_off_sec && !sm.is_lcd_suspended() && !sm.is_connected()) {
                std::cout << "[ev3menu] Auto poweroff triggered after " << idle_sec << "s idle." << std::endl;
                ev3::Display::update(); // an empty picture
                ::system("/sbin/poweroff || poweroff");
                break;
            }

            // Sleep (LCD blank / off) check
            int sleep_sec = get_sleep_seconds(sm.config().sleep);
            if (sleep_sec > 0 && idle_sec >= sleep_sec && !sm.is_lcd_suspended()) {
                if (!is_sleeping) {
                    is_sleeping = true;
                    ev3::Display::update(); // an empty picture
                }
            }

            // Always tick even while sleeping so RunnerScreen drains child stdout pipe
            bool tick_dirty = sm.tick();
            if (auto* s = sm.current_screen(); is_sleeping && !prog_running && s && s->is_running_program()) {
                is_sleeping = false; // started from a computer
                tick_dirty = true;
            }
            if (!is_sleeping && tick_dirty && !sm.is_lcd_suspended()) {
                canvas.mark_dirty();
            }
        }

        if (!is_sleeping && canvas.is_dirty() && !sm.is_lcd_suspended()) {
            // Re-check running program state right before drawing so we never clobber /dev/fb0
            if (auto* s = sm.current_screen(); s && s->is_running_program()) {
                s->on_tick();
            }
            if (!sm.is_lcd_suspended()) {
                sm.draw(canvas);
                ev3::Display::show(canvas.buffer());
                // only a program can draw over the menu
                if (auto* s = sm.current_screen(); s && s->is_running_program())
                    sm.set_last_fb_hash(ev3menu::ScreenManager::read_fb0_hash());
                canvas.clear_dirty();
            }
        }

        // Nothing to do until the next tick or button. Held buttons repeat.
        const auto next_tick = last_tick + std::chrono::milliseconds(tick_ms);
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(next_tick - std::chrono::steady_clock::now());
        const bool held = held_key != ev3menu::Key::None;
        wait_for_button(std::clamp(left, std::chrono::milliseconds(1), std::chrono::milliseconds(held ? 20 : 200)));
    }

    std::cout << "[ev3menu] Exiting cleanly." << std::endl;
    ev3::Leds::off();
    ev3::Display::update(); // nothing was drawn there

    return 0;
}
