#ifndef EV3_MENU_SCREEN_HPP
#define EV3_MENU_SCREEN_HPP

#include "Canvas.hpp"
#include <string>

namespace ev3menu {

enum class Key {
    None,
    Up,
    Down,
    Left,
    Right,
    Enter,
    Escape
};

class Screen {
public:
    virtual ~Screen() = default;

    virtual const std::string& title() const = 0;
    virtual void draw(Canvas& canvas) = 0;
    virtual bool on_key(Key key) = 0;
    virtual bool on_key_hold(Key /*key*/, int /*hold_ms*/) { return false; }
    virtual bool on_key_release(Key /*key*/) { return false; }
    virtual void on_tick() {}
    virtual bool is_running_program() const { return false; }
    virtual bool needs_periodic_redraw() const { return false; }
};

} // namespace ev3menu

#endif // EV3_MENU_SCREEN_HPP
