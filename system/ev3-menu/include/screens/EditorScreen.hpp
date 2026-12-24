#ifndef EV3_MENU_EDITOR_SCREEN_HPP
#define EV3_MENU_EDITOR_SCREEN_HPP

#include "Screen.hpp"
#include <array>
#include <functional>
#include <memory>
#include <string>

namespace ev3menu {

/**
 * @brief Dual-mode on-screen editor:
 *        - Text mode: Virtual QWERTY keyboard (Lower, Upper, Symbols)
 *        - IP mode: 4-octet dotted-decimal IPv4 digit selector
 */
class EditorScreen : public Screen {
public:
    enum class Mode {
        Text,
        Ip
    };

    enum class KeyboardLayout {
        Lower,
        Upper,
        Symbols
    };

    using SaveCallback = std::function<void(const std::string&)>;

    EditorScreen(Mode mode,
                 std::string title,
                 std::string initial,
                 SaveCallback on_save,
                 bool mask = false);

    static std::unique_ptr<EditorScreen> create_text(std::string title,
                                                     std::string initial,
                                                     bool mask,
                                                     SaveCallback on_save);

    static std::unique_ptr<EditorScreen> create_ip(std::string title,
                                                   std::string initial,
                                                   SaveCallback on_save);

    const std::string& title() const override { return title_; }
    void draw(Canvas& canvas) override;
    bool on_key(Key key) override;

private:
    void draw_text_editor(Canvas& canvas) const;
    void draw_ip_editor(Canvas& canvas) const;
    bool handle_text_key(Key key);
    bool handle_ip_key(Key key);
    void parse_ip_digits(const std::string& ip);
    std::string format_ip_digits() const;

    Mode mode_;
    std::string title_;
    std::string value_;
    bool mask_{false};
    SaveCallback on_save_;

    // Text keyboard state
    KeyboardLayout kb_layout_{KeyboardLayout::Lower};
    int kb_row_{1};
    int kb_col_{0};

    // IP editor state (12 digits across 4 octets)
    std::array<int, 12> ip_digits_{};
    int ip_idx_{0};
};

} // namespace ev3menu

#endif // EV3_MENU_EDITOR_SCREEN_HPP
