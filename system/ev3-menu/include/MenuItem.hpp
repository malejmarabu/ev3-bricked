#ifndef EV3_MENU_MENU_ITEM_HPP
#define EV3_MENU_MENU_ITEM_HPP

#include <string>
#include <functional>
#include <vector>

namespace ev3menu {

enum class ItemKind {
    Nav,       // Opens submenu
    Action,    // Runs lambda
    Toggle,    // Boolean toggle switch
    Choice,    // Cycles through options <Option>
    Slider,    // Number bar with min..max
    Info       // Read-only text
};

struct MenuItem {
    ItemKind kind{ItemKind::Nav};
    std::string label;
    std::string icon;
    std::string value_str;
    std::function<void()> on_action;

    // Toggle & Choice bindings
    bool* bool_val{nullptr};
    std::string* choice_val{nullptr};
    std::vector<std::string> options;

    // Slider binding
    int* int_val{nullptr};
    int min_val{0};
    int max_val{100};
    int step{5};
    std::string unit;

    // Factory methods matching reference spec
    static MenuItem Nav(std::string label, std::string icon = "", std::string val = "") {
        MenuItem m;
        m.kind = ItemKind::Nav;
        m.label = std::move(label);
        m.icon = std::move(icon);
        m.value_str = std::move(val);
        return m;
    }

    static MenuItem Action(std::string label, std::function<void()> action, std::string icon = "", std::string val = "") {
        MenuItem m;
        m.kind = ItemKind::Action;
        m.label = std::move(label);
        m.on_action = std::move(action);
        m.icon = std::move(icon);
        m.value_str = std::move(val);
        return m;
    }

    static MenuItem Toggle(std::string label, bool* val, std::string icon = "") {
        MenuItem m;
        m.kind = ItemKind::Toggle;
        m.label = std::move(label);
        m.bool_val = val;
        m.icon = std::move(icon);
        return m;
    }

    static MenuItem Choice(std::string label, std::string* val, std::vector<std::string> opts, std::string icon = "") {
        MenuItem m;
        m.kind = ItemKind::Choice;
        m.label = std::move(label);
        m.choice_val = val;
        m.options = std::move(opts);
        m.icon = std::move(icon);
        return m;
    }

    static MenuItem Slider(std::string label, int* val, int min, int max, int step, std::string unit = "", std::string icon = "") {
        MenuItem m;
        m.kind = ItemKind::Slider;
        m.label = std::move(label);
        m.int_val = val;
        m.min_val = min;
        m.max_val = max;
        m.step = step;
        m.unit = std::move(unit);
        m.icon = std::move(icon);
        return m;
    }

    static MenuItem Info(std::string label, std::string val, std::string icon = "") {
        MenuItem m;
        m.kind = ItemKind::Info;
        m.label = std::move(label);
        m.value_str = std::move(val);
        m.icon = std::move(icon);
        return m;
    }
};

} // namespace ev3menu

#endif // EV3_MENU_MENU_ITEM_HPP
