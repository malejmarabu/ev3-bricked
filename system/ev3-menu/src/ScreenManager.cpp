#include "ScreenManager.hpp"
#include "screens/RunnerScreen.hpp"
#include "ev3/ui.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <ifaddrs.h>
#include <iostream>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>

namespace ev3menu {

ScreenManager& ScreenManager::instance() {
    static ScreenManager inst;
    return inst;
}

uint64_t ScreenManager::read_fb0_hash() {
    const int fd = ::open("/dev/fb0", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    // The whole picture: a program may draw only in the middle of the screen.
    static std::vector<uint32_t> buf(32 * 1024);
    uint64_t h = 14695981039346656037ULL;
    ssize_t n;
    size_t total = 0;
    while ((n = ::read(fd, buf.data(), buf.size() * 4)) > 0) {
        for (size_t i = 0; i < static_cast<size_t>(n) / 4; ++i) h = (h ^ buf[i]) * 1099511628211ULL;
        total += static_cast<size_t>(n);
    }
    ::close(fd);
    return total ? h : 0;
}

ScreenManager::ScreenManager() {
    config_.load();
}

void ScreenManager::refresh_status_bar() {
    const auto net = NetMonitor::instance().status();
    cached_ip_ = net.get("net.ip");
    if (cached_ip_.empty()) cached_ip_ = net.get("host.name").empty() ? "EV3" : net.get("host.name");
    wifi_link_up_ = net.get("wifi.state") == "connected";
    usb_link_up_ = net.get("usb.state") == "connected";
    bt_connected_ = net.get("bt.state") == "connected";
    bt_hw_up_ = bt_connected_ || net.get("bt.state") == "on";
}

// Somebody wants to pair with the brick. The service waits 30 seconds for the answer.
void ScreenManager::ask_for_pairing() {
    const auto net = NetMonitor::instance().status();
    const std::string device = net.get("bt.request");
    if (device.empty()) {
        if (pairing_open_) {
            pairing_open_ = false;
            close_confirm(); // answered by the other side or too late
        }
        return;
    }
    if (pairing_open_ || confirm_open_ || lcd_suspended_ || !message_.empty()) return;
    if (auto* s = current_screen(); s && s->is_running_program()) return;
    auto answer = [this](const char* yes) {
        pairing_open_ = false;
        pairing_.send({"bt", "answer", yes}, nullptr);
    };
    const std::string code = net.get("bt.code");
    open_confirm("Pair with " + device + "?", [answer] { answer("1"); },
                 code.empty() ? "" : "Code " + code.substr(0, 3) + " " + code.substr(3),
                 [answer] { answer("0"); });
    confirm_sel_ = 0; // Yes: whoever reads the code usually agrees
    pairing_open_ = true;
}

void ScreenManager::push_screen(std::unique_ptr<Screen> screen) {
    stack_.push_back(std::move(screen));
}

void ScreenManager::pop_screen() {
    if (stack_.size() > 1) {
        stack_.pop_back();
    }
}

Screen* ScreenManager::current_screen() {
    return stack_.empty() ? nullptr : stack_.back().get();
}

void ScreenManager::message(std::string text) {
    if (!text.empty()) text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    message_ = std::move(text);
}

void ScreenManager::run_job(std::string activity, std::function<std::string()> work) {
    show_activity(&job_, std::move(activity));
    if (!job_.valid()) job_ = std::async(std::launch::async, std::move(work));
}

void ScreenManager::show_activity(const void* owner, std::string text) {
    activity_owner_ = owner;
    activity_ = std::move(text);
}

// Words on lines that are not wider than the given width
static std::vector<std::string> wrap(Canvas& canvas, const std::string& text, int width) {
    std::vector<std::string> lines(1);
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find(' ', at), text.size());
        std::string word = text.substr(at, end - at);
        at = end + 1;
        std::string& line = lines.back();
        if (line.empty() || canvas.measure_text(line + " " + word) <= width) line += (line.empty() ? "" : " ") + word;
        else lines.push_back(word);
        // a word that is longer than a line, like the name of a network
        while (canvas.measure_text(lines.back()) > width) {
            size_t n = lines.back().size() - 1;
            while (n > 1 && canvas.measure_text(lines.back().substr(0, n)) > width) --n;
            std::string rest = lines.back().substr(n);
            lines.back().resize(n);
            lines.push_back(std::move(rest));
        }
    }
    return lines;
}

void ScreenManager::toast(std::string msg, int duration_ms) {
    if (msg.size() > 28) return message(std::move(msg)); // does not fit into the status bar
    toast_msg_ = std::move(msg);
    toast_expires_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(duration_ms);
}

void ScreenManager::open_confirm(std::string text, std::function<void()> on_yes, std::string detail,
                                 std::function<void()> on_no) {
    confirm_open_ = true;
    confirm_text_ = std::move(text);
    confirm_detail_ = std::move(detail);
    confirm_sel_ = 1; // default No
    confirm_action_ = std::move(on_yes);
    confirm_no_action_ = std::move(on_no);
}

bool ScreenManager::tick() {
    auto now = std::chrono::steady_clock::now();
    bool need_redraw = false;
    if (!toast_msg_.empty() && now > toast_expires_) {
        toast_msg_.clear();
        need_redraw = true;
    }
    need_redraw |= !activity_.empty();
    if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        hide_activity(&job_);
        message(job_.get());
        need_redraw = true;
    }
    pairing_.deliver();
    if (const unsigned version = NetMonitor::instance().version(); version != net_version_) {
        net_version_ = version;
        refresh_status_bar();
        ask_for_pairing();
        need_redraw = true;
    }
    // A computer has started a program.
    if (auto* s = current_screen(); s && !s->is_running_program()) {
        std::string name;
        if (const pid_t pid = RunnerScreen::remote_program(name); pid > 0) {
            if (auto* old = dynamic_cast<RunnerScreen*>(s); old && old->is_remote()) pop_screen();
            confirm_open_ = choice_modal_open_ = power_modal_open_ = false;
            message_.clear();
            push_screen(std::make_unique<RunnerScreen>(name, pid));
            need_redraw = true;
        }
    }
    if (auto* s = current_screen()) {
        // Ask before the tick too: on_tick() consumes the pending changes
        if (s->needs_periodic_redraw()) {
            need_redraw = true;
        }
        s->on_tick();
        if (auto* after = current_screen(); after && after->needs_periodic_redraw()) {
            need_redraw = true;
        }
    }
    return need_redraw;
}

void ScreenManager::open_choice_modal(std::string* val_ptr, std::vector<std::string> opts, std::function<void()> on_changed) {
    if (!val_ptr || opts.empty()) return;
    choice_val_ptr_ = val_ptr;
    choice_opts_ = std::move(opts);
    choice_changed_action_ = std::move(on_changed);
    choice_modal_open_ = true;
    choice_ignore_first_enter_ = false;
    choice_modal_sel_ = 0;
    for (size_t i = 0; i < choice_opts_.size(); ++i) {
        if (choice_opts_[i] == *choice_val_ptr_) {
            choice_modal_sel_ = static_cast<int>(i);
            break;
        }
    }
}

void ScreenManager::draw(Canvas& canvas) {
    canvas.set_inverted(config_.invert);
    canvas.clear();

    // 1. Top Status Bar: Left = Active IP (unrestricted up to available space), Right = Status icons + Battery
    int right_edge = 175;
    if (!toast_msg_.empty()) {
        int tw = canvas.measure_text(toast_msg_);
        int bx = std::max(1, 175 - tw - 4);
        right_edge = bx - 2;
        canvas.fill_round_rect(bx, 1, tw + 4, 9, 1, true);
        canvas.text(toast_msg_, bx + 2, 2, false);
    } else {
        int rx = 175;
        int32_t mv = ev3::Battery::voltage_mv();
        int batt_pct = (mv > 0) ? std::clamp(ev3::Battery::percentage(), 0, 100) : -1;
        std::string batt_str;
        if (config_.batt_unit == "V" && mv > 0) {
            char vbuf[16];
            std::snprintf(vbuf, sizeof(vbuf), "%.2fV", mv / 1000.0f);
            batt_str = vbuf;
        } else {
            batt_str = (batt_pct >= 0) ? (std::to_string(batt_pct) + "%") : "--%";
        }
        int bw = canvas.measure_text(batt_str);
        canvas.text(batt_str, rx - bw, 2, true);
        rx -= (bw + 5);

        // Battery symbol (11x7 px)
        rx -= 12;
        canvas.stroke_rect(rx, 2, 11, 7, true);
        canvas.rect(rx + 11, 4, 1, 3, true);
        if (batt_pct > 0) {
            int fill_bars = std::max(1, (batt_pct * 7) / 100);
            canvas.rect(rx + 2, 4, fill_bars, 3, true);
        }

        // USB
        if (usb_link_up_) {
            rx -= 10;
            canvas.icon7("usb", rx, 2, true);
        }
        // Bluetooth
        if (bt_hw_up_) {
            rx -= 10;
            canvas.icon7("bt", rx, 2, true);
        }
        // Wi-Fi
        if (wifi_link_up_) {
            rx -= 10;
            canvas.icon7("wifi", rx, 2, true);
        }
        right_edge = rx - 2;
    }

    // IP address fits seamlessly into all remaining space on the left
    if (right_edge > 30) canvas.text(cached_ip_, 3, 2, true, right_edge - 4);
    canvas.rect(0, 10, LCD_WIDTH, 1, true);

    // 2. Active Screen
    if (auto* s = current_screen()) {
        s->draw(canvas);
    }

    // 3. Modals
    if (!message_.empty() || (!activity_.empty() && !confirm_open_)) {
        const bool running = message_.empty();
        const int bw = 160;
        auto lines = wrap(canvas, running ? activity_ : message_, bw - 20);
        if (lines.size() > 7) lines.resize(7);
        const int bh = static_cast<int>(lines.size()) * 11 + (running ? 26 : 34);
        const int bx = (LCD_WIDTH - bw) / 2, by = std::max(11, (LCD_HEIGHT + 10 - bh) / 2);
        canvas.frame(bx, by, bw, bh);
        int y = by + 9;
        for (const auto& l : lines) {
            canvas.text(l, (LCD_WIDTH - canvas.measure_text(l)) / 2, y, true);
            y += 11;
        }
        if (running) {
            // three moving squares
            const auto step = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count() / 300 % 3;
            for (int i = 0; i < 3; ++i) {
                const int x = LCD_WIDTH / 2 - 11 + i * 9;
                if (i == step) canvas.rect(x, y + 2, 5, 5, true);
                else canvas.stroke_rect(x, y + 2, 5, 5, true);
            }
        } else {
            canvas.round_rect(LCD_WIDTH / 2 - 20, y + 1, 40, 14, 2, true);
            canvas.text("OK", (LCD_WIDTH - canvas.measure_text("OK")) / 2, y + 4, true);
        }
    } else if (confirm_open_) {
        // HTML v7 drawConfirmModal: bw=146, bh=62
        const int bw = 146, bh = 62;
        const int bx = (LCD_WIDTH - bw) / 2;
        const int by = (LCD_HEIGHT - bh) / 2;
        canvas.frame(bx, by, bw, bh);

        int tw = canvas.measure_text(confirm_text_);
        canvas.text(confirm_text_, std::max(bx + 8, (LCD_WIDTH - tw) / 2), by + (confirm_detail_.empty() ? 15 : 9), true, bw - 16);
        canvas.text(confirm_detail_, (LCD_WIDTH - canvas.measure_text(confirm_detail_)) / 2, by + 22, true, bw - 16);

        int btn_y = by + 35;
        if (confirm_sel_ == 0) canvas.round_rect(bx + 22, btn_y, 44, 15, 2, true);
        canvas.text("Yes", bx + 35, btn_y + 4, true);

        if (confirm_sel_ == 1) canvas.round_rect(bx + 80, btn_y, 44, 15, 2, true);
        canvas.text("No", bx + 96, btn_y + 4, true);
    } else if (power_modal_open_) {
        // HTML v7 drawModalList for power: 3 items, row_h=18, bh=12 + 3*18 = 66, bw=122
        const int bw = 122;
        const int bh = 12 + 3 * 18;
        const int bx = (LCD_WIDTH - bw) / 2;
        const int by = (LCD_HEIGHT - bh) / 2;
        canvas.frame(bx, by, bw, bh);

        const struct { const char* label; const char* icon; } opts[] = {
            {"Power Off", "power"},
            {"Reboot",    "reboot"},
            {"Cancel",    "close"}
        };

        for (int i = 0; i < 3; ++i) {
            int oy = by + 6 + i * 18;
            if (power_modal_sel_ == i) {
                canvas.round_rect(bx + 6, oy, bw - 12, 16, 2, true);
            }
            canvas.icon7(opts[i].icon, bx + 11, oy + 4, true);
            canvas.text(opts[i].label, bx + 23, oy + 4, true, bw - 32);
        }
    } else if (choice_modal_open_) {
        // HTML v7 openChoicePopup: drawModalList for options
        const int row_h = 18;
        const int total_opts = static_cast<int>(choice_opts_.size());
        const bool scrollable = total_opts > 5;
        const int pad = scrollable ? 9 : 6;
        const int bh = std::min(114, pad * 2 + total_opts * row_h);
        const int bw = 122;
        const int bx = (LCD_WIDTH - bw) / 2;
        const int by = std::max(12, (LCD_HEIGHT - bh) / 2);
        canvas.frame(bx, by, bw, bh);

        int max_vis = (bh - pad * 2) / row_h;
        if (choice_modal_sel_ < choice_modal_top_) {
            choice_modal_top_ = choice_modal_sel_;
        } else if (choice_modal_sel_ >= choice_modal_top_ + max_vis) {
            choice_modal_top_ = choice_modal_sel_ - max_vis + 1;
        }
        if (choice_modal_top_ + max_vis > total_opts) {
            choice_modal_top_ = std::max(0, total_opts - max_vis);
        }

        const int item_w = (total_opts > max_vis) ? (bw - 17) : (bw - 12);
        for (int i = 0; i < max_vis && (choice_modal_top_ + i) < total_opts; ++i) {
            int idx = choice_modal_top_ + i;
            int oy = by + pad + i * row_h;
            if (choice_modal_sel_ == idx) {
                canvas.round_rect(bx + 6, oy, item_w, 16, 2, true);
            }
            if (choice_val_ptr_ && *choice_val_ptr_ == choice_opts_[idx]) {
                canvas.icon7("exec", bx + 11, oy + 4, true);
            }
            canvas.text(choice_opts_[idx], bx + 23, oy + 4, true, item_w - 20);
        }

        canvas.frame_scrollbar(bx, by, bw, bh, pad, choice_modal_top_, max_vis, total_opts);
    }
}

bool ScreenManager::on_key(Key key) {
    if (!message_.empty()) {
        message_.clear();
        return true;
    }
    if (!activity_.empty() && !confirm_open_) {
        if (key == Key::Escape) activity_.clear();
        return true;
    }
    if (choice_modal_open_) {
        int count = static_cast<int>(choice_opts_.size());
        if (count == 0) {
            close_choice_modal();
            return true;
        }
        constexpr int row_h = 18;
        const bool scrollable = count > 5;
        const int pad = scrollable ? 9 : 6;
        const int bh = std::min(114, pad * 2 + count * row_h);
        const int max_vis = (bh - pad * 2) / row_h;

        if (key == Key::Up) {
            choice_modal_sel_ = (choice_modal_sel_ + count - 1) % count;
            if (choice_modal_sel_ < choice_modal_top_) {
                choice_modal_top_ = choice_modal_sel_;
            } else if (choice_modal_sel_ >= choice_modal_top_ + max_vis) {
                choice_modal_top_ = std::max(0, choice_modal_sel_ - max_vis + 1);
            }
            return true;
        }
        if (key == Key::Down) {
            choice_modal_sel_ = (choice_modal_sel_ + 1) % count;
            if (choice_modal_sel_ < choice_modal_top_) {
                choice_modal_top_ = choice_modal_sel_;
            } else if (choice_modal_sel_ >= choice_modal_top_ + max_vis) {
                choice_modal_top_ = std::max(0, choice_modal_sel_ - max_vis + 1);
            }
            return true;
        }
        if (key == Key::Escape) {
            close_choice_modal();
            return true;
        }
        if (key == Key::Enter) {
            if (choice_ignore_first_enter_) {
                // Must wait for key release before accepting Enter selection!
                return true;
            }
            if (choice_val_ptr_ && choice_modal_sel_ >= 0 && choice_modal_sel_ < count) {
                *choice_val_ptr_ = choice_opts_[choice_modal_sel_];
                config_.save();
                if (choice_changed_action_) choice_changed_action_();
            }
            close_choice_modal();
            return true;
        }
        return true;
    }

    if (confirm_open_) {
        if (key == Key::Left || key == Key::Right) {
            confirm_sel_ ^= 1;
            return true;
        }
        if (key == Key::Escape || key == Key::Enter) {
            const auto act = key == Key::Enter && confirm_sel_ == 0 ? confirm_action_ : confirm_no_action_;
            close_confirm();
            if (act) act();
            return true;
        }
        return true;
    }

    if (power_modal_open_) {
        if (key == Key::Up) {
            power_modal_sel_ = (power_modal_sel_ + 2) % 3;
            return true;
        }
        if (key == Key::Down) {
            power_modal_sel_ = (power_modal_sel_ + 1) % 3;
            return true;
        }
        if (key == Key::Escape) {
            close_power_modal();
            return true;
        }
        if (key == Key::Enter) {
            int sel = power_modal_sel_;
            close_power_modal();
            if (sel == 0) {
                toast("Powering off...");
                system("poweroff &");
            } else if (sel == 1) {
                toast("Rebooting...");
                system("reboot &");
            }
            return true;
        }
        return true;
    }

    if (auto* s = current_screen()) {
        return s->on_key(key);
    }
    return false;
}

bool ScreenManager::on_key_hold(Key key, int hold_ms) {
    if (choice_modal_open_ || confirm_open_ || power_modal_open_) {
        return false;
    }
    if (auto* s = current_screen()) {
        return s->on_key_hold(key, hold_ms);
    }
    return false;
}

bool ScreenManager::on_key_release(Key key) {
    if (key == Key::Enter && choice_modal_open_) {
        choice_ignore_first_enter_ = false;
    }
    if (choice_modal_open_ || confirm_open_ || power_modal_open_) {
        return false;
    }
    if (auto* s = current_screen()) {
        return s->on_key_release(key);
    }
    return false;
}

} // namespace ev3menu
