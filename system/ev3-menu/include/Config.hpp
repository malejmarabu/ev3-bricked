#ifndef EV3_MENU_CONFIG_HPP
#define EV3_MENU_CONFIG_HPP

#include <cstdio>
#include <string>
#include <unordered_map>
#include <fstream>
#include <sstream>

namespace ev3menu {

// Settings of the menu. The ones of the network belong to ev3netd.
struct MenuConfig {
    std::string sleep = "1 min";
    bool invert = false;
    std::string batt_unit = "%";
    int vol = 70;
    bool click = true;
    std::string led = "Green";
    std::string led_trig = "default-on";
    std::string gov = "ondemand";
    std::string auto_off = "15 min";

    void load(const std::string& path = "/etc/ev3menu.conf") {
        auto safe_stoi = [](const std::string& str, int def) -> int {
            if (str.empty()) return def;
            try {
                return std::stoi(str);
            } catch (...) {
                return def;
            }
        };

        std::ifstream in(path);
        if (!in.is_open()) return;
        std::string line;
        while (std::getline(in, line)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            if (k == "sleep") sleep = v;
            else if (k == "invert") invert = (v == "1" || v == "true");
            else if (k == "battUnit" || k == "batt_unit") batt_unit = v;
            else if (k == "vol") vol = safe_stoi(v, 80);
            else if (k == "click") click = (v == "1" || v == "true");
            else if (k == "led") led = v;
            else if (k == "ledTrig" || k == "led_trig") led_trig = v;
            else if (k == "gov") gov = v;
            else if (k == "off" || k == "auto_off") auto_off = v;
        }
    }

    void save(const std::string& path = "/etc/ev3menu.conf") const {
        // Replaced in one step: the brick may lose power at any moment.
        const std::string tmp = path + ".new";
        std::ofstream out(tmp);
        if (!out.is_open()) return;
        out << "sleep=" << sleep << "\n"
            << "invert=" << (invert ? "1" : "0") << "\n"
            << "battUnit=" << batt_unit << "\n"
            << "vol=" << vol << "\n"
            << "click=" << click << "\n"
            << "led=" << led << "\n"
            << "ledTrig=" << led_trig << "\n"
            << "gov=" << gov << "\n"
            << "off=" << auto_off << "\n";
        out.close();
        if (out) std::rename(tmp.c_str(), path.c_str());
    }
};

} // namespace ev3menu

#endif // EV3_MENU_CONFIG_HPP
