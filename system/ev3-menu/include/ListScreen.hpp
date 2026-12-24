#ifndef EV3_MENU_LIST_SCREEN_HPP
#define EV3_MENU_LIST_SCREEN_HPP

#include "Screen.hpp"
#include "MenuItem.hpp"
#include <vector>

namespace ev3menu {

class ListScreen : public Screen {
public:
    explicit ListScreen(std::string title, bool is_home = false);

    const std::string& title() const override { return title_; }
    void draw(Canvas& canvas) override;
    bool on_key(Key key) override;

    void set_items(std::vector<MenuItem> items);
    std::vector<MenuItem>& items() { return items_; }

protected:
    void draw_header(Canvas& canvas, const std::string& text, bool has_back);

    std::string title_;
    bool is_home_{false};
    std::vector<MenuItem> items_;
    int selected_idx_{0};
    int top_visible_idx_{0};
};

} // namespace ev3menu

#endif // EV3_MENU_LIST_SCREEN_HPP
