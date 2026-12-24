#ifndef EV3_MENU_VIEWER_SCREEN_HPP
#define EV3_MENU_VIEWER_SCREEN_HPP

#include "Screen.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace ev3menu {

/**
 * @brief Read-only text/log file viewer with line numbers, RO badge,
 *        and vertical/horizontal scrolling.
 */
class ViewerScreen : public Screen {
public:
    ViewerScreen(std::string title,
                 std::vector<std::string> lines,
                 std::string size_label = "");

    explicit ViewerScreen(const std::filesystem::path& file_path);

    const std::string& title() const override { return title_; }
    void draw(Canvas& canvas) override;
    bool on_key(Key key) override;

private:
    static std::string format_size(std::uintmax_t bytes);

    std::string title_;
    std::vector<std::string> lines_;
    std::string size_label_;
    int top_line_{0};
    int left_col_{0};
    int max_line_len_{0};
};

} // namespace ev3menu

#endif // EV3_MENU_VIEWER_SCREEN_HPP
