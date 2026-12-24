#ifndef EV3_MENU_SCREEN_MANAGER_HPP
#define EV3_MENU_SCREEN_MANAGER_HPP

#include "Screen.hpp"
#include "Config.hpp"
#include "NetMonitor.hpp"
#include <memory>
#include <vector>
#include <string>
#include <chrono>
#include <functional>
#include <future>

namespace ev3menu {

class ScreenManager {
public:
    static ScreenManager& instance();

    void push_screen(std::unique_ptr<Screen> screen);
    void pop_screen();
    Screen* current_screen();

    MenuConfig& config() { return config_; }
    const MenuConfig& config() const { return config_; }

    void toast(std::string msg, int duration_ms = 1800);
    // A window with a text of several lines, closed with any button
    void message(std::string text);
    // Runs work in another thread behind a window and then shows the text that it returns.
    void run_job(std::string activity, std::function<std::string()> work);
    // A window while something is running; Back hides it. The owner closes only its own one.
    void show_activity(const void* owner, std::string text);
    void hide_activity(const void* owner) { if (activity_owner_ == owner) activity_.clear(); }

    void draw(Canvas& canvas);
    bool on_key(Key key);
    bool on_key_hold(Key key, int hold_ms);
    bool on_key_release(Key key);
    bool tick();

    void consume_held_key() { held_key_consumed_ = true; }
    bool is_held_key_consumed() const { return held_key_consumed_; }
    void clear_held_key_consumed() { held_key_consumed_ = false; }

    // Modals
    bool is_power_modal_open() const { return power_modal_open_; }
    void open_power_modal() { power_modal_open_ = true; power_modal_sel_ = 2; }
    void close_power_modal() { power_modal_open_ = false; }

    bool is_confirm_dialog_open() const { return confirm_open_; }
    // The detail is a second line. on_no also runs when the dialog is closed with Escape.
    void open_confirm(std::string text, std::function<void()> on_yes, std::string detail = {},
                      std::function<void()> on_no = nullptr);
    void close_confirm() { confirm_open_ = false; }

    // Choice list modal
    bool is_choice_modal_open() const { return choice_modal_open_; }
    void open_choice_modal(std::string* val_ptr, std::vector<std::string> opts, std::function<void()> on_changed = nullptr);
    void close_choice_modal() { choice_modal_open_ = false; }
    void set_choice_modal_ignore_first_enter(bool ign) { choice_ignore_first_enter_ = ign; }

    bool is_lcd_suspended() const { return lcd_suspended_; }
    void set_lcd_suspended(bool s) { lcd_suspended_ = s; }
    // A computer is connected by USB or Bluetooth, so the brick is in use.
    bool is_connected() const { return usb_link_up_ || bt_connected_; }

    static uint64_t read_fb0_hash();
    void set_last_fb_hash(uint64_t h) { last_fb_hash_ = h; }
    uint64_t last_fb_hash() const { return last_fb_hash_; }

private:
    ScreenManager();
    void refresh_status_bar();
    void ask_for_pairing();

    std::vector<std::unique_ptr<Screen>> stack_;
    MenuConfig config_;
    bool lcd_suspended_{false};
    uint64_t last_fb_hash_{0};
    bool held_key_consumed_{false};

    std::string cached_ip_{"No IP"};
    bool wifi_link_up_{false};
    bool usb_link_up_{false};
    bool bt_hw_up_{false};
    bool bt_connected_{false};
    unsigned net_version_{0};
    bool pairing_open_{false};
    NetRequests pairing_;

    std::string toast_msg_;
    std::chrono::steady_clock::time_point toast_expires_;

    std::string message_, activity_;
    const void* activity_owner_{nullptr};
    std::future<std::string> job_;

    bool power_modal_open_{false};
    int power_modal_sel_{0};

    bool confirm_open_{false};
    std::string confirm_text_;
    int confirm_sel_{1}; // 0=Yes, 1=No
    std::string confirm_detail_;
    std::function<void()> confirm_action_;
    std::function<void()> confirm_no_action_;

    bool choice_modal_open_{false};
    bool choice_ignore_first_enter_{false};
    std::string* choice_val_ptr_{nullptr};
    std::vector<std::string> choice_opts_;
    int choice_modal_sel_{0};
    int choice_modal_top_{0};
    std::function<void()> choice_changed_action_;
};

} // namespace ev3menu

#endif // EV3_MENU_SCREEN_MANAGER_HPP
