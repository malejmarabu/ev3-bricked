#include "screens/EditorScreen.hpp"
#include "ScreenManager.hpp"
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace ev3menu {

namespace {

const std::vector<std::vector<std::string>>& get_kb_rows(EditorScreen::KeyboardLayout layout) {
    static const std::vector<std::vector<std::string>> kLower = {
        {"1","2","3","4","5","6","7","8","9","0"},
        {"q","w","e","r","t","y","u","i","o","p"},
        {"a","s","d","f","g","h","j","k","l","-"},
        {"SH","z","x","c","v","b","n","m","_","."},
        {"SYM","SPACE","DEL","OK"}
    };
    static const std::vector<std::vector<std::string>> kUpper = {
        {"1","2","3","4","5","6","7","8","9","0"},
        {"Q","W","E","R","T","Y","U","I","O","P"},
        {"A","S","D","F","G","H","J","K","L","-"},
        {"SH","Z","X","C","V","B","N","M","_","."},
        {"SYM","SPACE","DEL","OK"}
    };
    static const std::vector<std::vector<std::string>> kSym = {
        {"!","@","#","$","%","^","&","*","(",")"},
        {"-","_","=","+","[","]","{","}","|","\\"},
        {":",";","\"","'","<",">",",",".","?","/"},
        {"~","`","\xC2\xB0","1","2","3","4","5","6","7"},
        {"ABC","SPACE","DEL","OK"}
    };

    switch (layout) {
        case EditorScreen::KeyboardLayout::Upper:   return kUpper;
        case EditorScreen::KeyboardLayout::Symbols: return kSym;
        case EditorScreen::KeyboardLayout::Lower:
        default:                                    return kLower;
    }
}

} // namespace

EditorScreen::EditorScreen(Mode mode,
                           std::string title,
                           std::string initial,
                           SaveCallback on_save,
                           bool mask)
    : mode_(mode),
      title_(std::move(title)),
      value_(std::move(initial)),
      mask_(mask),
      on_save_(std::move(on_save)) {
    if (mode_ == Mode::Ip) {
        parse_ip_digits(value_.empty() ? "192.168.1.1" : value_);
    }
}

std::unique_ptr<EditorScreen> EditorScreen::create_text(std::string title,
                                                        std::string initial,
                                                        bool mask,
                                                        SaveCallback on_save) {
    return std::make_unique<EditorScreen>(Mode::Text, std::move(title), std::move(initial), std::move(on_save), mask);
}

std::unique_ptr<EditorScreen> EditorScreen::create_ip(std::string title,
                                                      std::string initial,
                                                      SaveCallback on_save) {
    return std::make_unique<EditorScreen>(Mode::Ip, std::move(title), std::move(initial), std::move(on_save), false);
}

void EditorScreen::parse_ip_digits(const std::string& ip) {
    ip_digits_.fill(0);
    std::stringstream ss(ip);
    std::string segment;
    for (int i = 0; i < 4; ++i) {
        int val = 0;
        if (std::getline(ss, segment, '.')) {
            val = std::clamp(std::atoi(segment.c_str()), 0, 255);
        }
        ip_digits_[i * 3 + 0] = (val / 100) % 10;
        ip_digits_[i * 3 + 1] = (val / 10) % 10;
        ip_digits_[i * 3 + 2] = val % 10;
    }
}

std::string EditorScreen::format_ip_digits() const {
    std::string out;
    for (int i = 0; i < 4; ++i) {
        if (i > 0) out.push_back('.');
        int octet = ip_digits_[i * 3] * 100 + ip_digits_[i * 3 + 1] * 10 + ip_digits_[i * 3 + 2];
        octet = std::clamp(octet, 0, 255);
        out += std::to_string(octet);
    }
    return out;
}

void EditorScreen::draw(Canvas& canvas) {
    // Header
    canvas.text("<", 4, 13, true);
    canvas.text(title_, 11, 13, true, 161);
    canvas.rect(0, 22, LCD_WIDTH, 1, true);

    if (mode_ == Mode::Text) {
        draw_text_editor(canvas);
    } else {
        draw_ip_editor(canvas);
    }
}

void EditorScreen::draw_text_editor(Canvas& canvas) const {
    canvas.round_rect(4, 25, 170, 15, 2, true);
    std::string disp = mask_ ? std::string(value_.size(), '*') : value_;
    disp.push_back('_');
    constexpr size_t kMaxChars = 26;
    if (disp.size() > kMaxChars) {
        disp = disp.substr(disp.size() - kMaxChars);
    }
    canvas.text(disp, 8, 29, true);

    const auto& kb = get_kb_rows(kb_layout_);
    constexpr int start_y = 43;
    constexpr int row_h = 16;

    for (int r = 0; r < static_cast<int>(kb.size()); ++r) {
        const auto& row = kb[r];
        int ry = start_y + r * row_h;

        if (r < 4) {
            constexpr int kw = 16;
            for (int c = 0; c < static_cast<int>(row.size()); ++c) {
                int kx = 4 + c * 17;
                bool sel = (kb_row_ == r && kb_col_ == c);
                if (sel) {
                    canvas.round_rect(kx, ry, kw, 14, 2, true);
                }
                const std::string& key = row[c];
                if (key == "SH") {
                    canvas.icon7("shift", kx + 4, ry + 3, true);
                } else {
                    canvas.text(key, kx + 5, ry + 4, true);
                }
            }
        } else {
            struct SpecialKeySpec {
                std::string_view label;
                int x;
                int w;
            };
            const SpecialKeySpec specs[4] = {
                {row[0], 4, 30},
                {"SPACE", 36, 68},
                {"DEL", 106, 34},
                {"OK", 142, 32}
            };
            for (int c = 0; c < 4; ++c) {
                const auto& sp = specs[c];
                bool sel = (kb_row_ == r && kb_col_ == c);
                canvas.round_rect(sp.x, ry, sp.w, 14, 2, true);
                if (sel) {
                    canvas.round_rect(sp.x + 1, ry + 1, sp.w - 2, 12, 1, true);
                }
                int tw = canvas.measure_text(sp.label);
                canvas.text(sp.label, sp.x + ((sp.w - tw) >> 1), ry + 4, true);
            }
        }
    }
}

void EditorScreen::draw_ip_editor(Canvas& canvas) const {
    constexpr int start_x = 12;
    constexpr int box_y = 62;
    int cx = start_x;

    for (int i = 0; i < 12; ++i) {
        if (i > 0 && i % 3 == 0) {
            canvas.text(".", cx, box_y + 6, true);
            cx += 6;
        }
        bool sel = (ip_idx_ == i);
        if (sel) {
            canvas.round_rect(cx, box_y, 11, 17, 2, true);
        }
        canvas.text(std::to_string(ip_digits_[i]), cx + 3, box_y + 5, true);
        cx += 11;
    }

    canvas.text("Arrows: edit   OK: save", 14, 108, true);
}

bool EditorScreen::on_key(Key key) {
    if (key == Key::Escape) {
        ScreenManager::instance().pop_screen();
        return true;
    }
    return (mode_ == Mode::Text) ? handle_text_key(key) : handle_ip_key(key);
}

bool EditorScreen::handle_text_key(Key key) {
    const auto& kb = get_kb_rows(kb_layout_);
    const int num_rows = static_cast<int>(kb.size());
    const int row_len = static_cast<int>(kb[kb_row_].size());

    switch (key) {
        case Key::Up:
            kb_row_ = (kb_row_ + num_rows - 1) % num_rows;
            kb_col_ = std::min(kb_col_, static_cast<int>(kb[kb_row_].size()) - 1);
            return true;
        case Key::Down:
            kb_row_ = (kb_row_ + 1) % num_rows;
            kb_col_ = std::min(kb_col_, static_cast<int>(kb[kb_row_].size()) - 1);
            return true;
        case Key::Left:
            kb_col_ = (kb_col_ + row_len - 1) % row_len;
            return true;
        case Key::Right:
            kb_col_ = (kb_col_ + 1) % row_len;
            return true;
        case Key::Enter: {
            const std::string& ch = kb[kb_row_][kb_col_];
            if (ch == "SH") {
                kb_layout_ = (kb_layout_ == KeyboardLayout::Lower)
                                 ? KeyboardLayout::Upper
                                 : KeyboardLayout::Lower;
            } else if (ch == "SYM") {
                kb_layout_ = KeyboardLayout::Symbols;
            } else if (ch == "ABC") {
                kb_layout_ = KeyboardLayout::Lower;
            } else if (ch == "SPACE") {
                value_.push_back(' ');
            } else if (ch == "DEL") {
                // one character may have more bytes in UTF-8
                while (!value_.empty() && (value_.back() & 0xC0) == 0x80) value_.pop_back();
                if (!value_.empty()) value_.pop_back();
            } else if (ch == "OK") {
                auto cb = std::move(on_save_);
                std::string result = value_;
                ScreenManager::instance().pop_screen();
                if (cb) cb(result);
            } else {
                value_ += ch;
            }
            return true;
        }
        default:
            return false;
    }
}

bool EditorScreen::handle_ip_key(Key key) {
    const int max_d = (ip_idx_ % 3 == 0) ? 2 : 9;

    switch (key) {
        case Key::Left:
            ip_idx_ = (ip_idx_ + 11) % 12;
            return true;
        case Key::Right:
            ip_idx_ = (ip_idx_ + 1) % 12;
            return true;
        case Key::Up:
            ip_digits_[ip_idx_] = (ip_digits_[ip_idx_] + 1) % (max_d + 1);
            return true;
        case Key::Down:
            ip_digits_[ip_idx_] = (ip_digits_[ip_idx_] + max_d) % (max_d + 1);
            return true;
        case Key::Enter: {
            auto cb = std::move(on_save_);
            std::string ip_str = format_ip_digits();
            ScreenManager::instance().pop_screen();
            if (cb) cb(ip_str);
            return true;
        }
        default:
            return false;
    }
}

} // namespace ev3menu
