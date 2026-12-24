#include "screens/SettingsScreen.hpp"
#include "screens/ViewerScreen.hpp"
#include "Files.hpp"
#include "ScreenManager.hpp"
#include "ev3/sound.hpp"
#include "ev3/ui.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sstream>
#include <sys/klog.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>

namespace ev3menu {

namespace {

ev3::LedColor parse_led_color(const std::string& name) {
    if (name == "Green") return ev3::LedColor::Green;
    if (name == "Red")   return ev3::LedColor::Red;
    if (name == "Amber") return ev3::LedColor::Orange;
    return ev3::LedColor::Off;
}

std::string format_uptime_mmss() {
    std::ifstream in("/proc/uptime");
    double up_sec = 0.0;
    if (in >> up_sec) {
        long total = static_cast<long>(up_sec);
        long hours = total / 3600;
        long mins = (total % 3600) / 60;
        long secs = total % 60;
        char buf[32];
        if (hours > 0) {
            std::snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", hours, mins, secs);
        } else {
            std::snprintf(buf, sizeof(buf), "%02ld:%02ld", mins, secs);
        }
        return buf;
    }
    return "00:00";
}

std::string format_statvfs_pair(const char* path, bool prefer_mb) {
    struct statvfs st{};
    if (::statvfs(path, &st) != 0 || st.f_blocks == 0) {
        return "--";
    }
    double total_bytes = static_cast<double>(st.f_blocks) * static_cast<double>(st.f_frsize);
    double avail_bytes = static_cast<double>(st.f_bavail) * static_cast<double>(st.f_frsize);
    double used_bytes = std::max(0.0, total_bytes - avail_bytes);
    char buf[48];
    if (prefer_mb || total_bytes < 1024.0 * 1024.0 * 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.0f MB / %.0f MB",
                      used_bytes / (1024.0 * 1024.0),
                      total_bytes / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f GB / %.1f GB",
                      used_bytes / (1024.0 * 1024.0 * 1024.0),
                      total_bytes / (1024.0 * 1024.0 * 1024.0));
    }
    return buf;
}

} // namespace

void apply_audio_led(const MenuConfig& config) {
    ev3::Sound::set_volume(config.vol);
    const ev3::LedColor color = parse_led_color(config.led);
    // A trigger takes over all four diodes, so it goes first and a plain colour needs none.
    ev3::Leds::set_trigger(config.led_trig == "default-on" ? "none" : config.led_trig);
    if (config.led_trig == "default-on" || config.led_trig == "none") ev3::Leds::set(color);
}

void apply_governor(const std::string& governor) {
    if (governor.empty()) return;
    static const char* const path = "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor";
    std::string now;
    std::ifstream(path) >> now;
    if (now == governor) return;
    // the kernel loads the module of the governor by itself
    std::ofstream(path) << governor << std::endl;
}

// ============================================================================
// SettingsScreen
// ============================================================================

std::string& SettingsScreen::battery_unit() {
    return ScreenManager::instance().config().batt_unit;
}

SettingsScreen::SettingsScreen()
    : ListScreen("Settings", false) {
    rebuild_items();
}

void SettingsScreen::rebuild_items() {
    auto& cfg = ScreenManager::instance().config();
    std::vector<MenuItem> list;

    list.push_back(MenuItem::Choice(
        "Sleep After", &cfg.sleep, {"30 s", "1 min", "5 min", "Never"}, "screen"));

    list.push_back(MenuItem::Toggle("Invert Colors", &cfg.invert, "screen"));

    auto add_nav = [&](std::string lbl, std::string ic, std::function<void()> fn) {
        auto m = MenuItem::Nav(std::move(lbl), std::move(ic));
        m.on_action = std::move(fn);
        list.push_back(std::move(m));
    };

    add_nav("Audio & LED", "sound", []() {
        ScreenManager::instance().push_screen(std::make_unique<AudioLedScreen>());
    });
    add_nav("Power & CPU", "power", []() {
        ScreenManager::instance().push_screen(std::make_unique<PowerCpuScreen>());
    });
    add_nav("Storage", "disk", []() {
        ScreenManager::instance().push_screen(std::make_unique<StorageScreen>());
    });
    add_nav("System Info", "info", []() {
        ScreenManager::instance().push_screen(std::make_unique<SystemInfoScreen>());
    });

    list.push_back(MenuItem::Action(
        "Reset Defaults",
        [this]() {
            ScreenManager::instance().open_confirm("Reset all settings?", [this]() {
                auto& c = ScreenManager::instance().config();
                c = MenuConfig{};
                c.save();
                apply_audio_led(c);
                apply_governor(c.gov);
                rebuild_items();
                ScreenManager::instance().toast("Defaults restored");
            });
        },
        "reboot"));

    set_items(std::move(list));
}

// ============================================================================
// AudioLedScreen
// ============================================================================

AudioLedScreen::AudioLedScreen()
    : ListScreen("Audio & LED", false) {
    auto& cfg = ScreenManager::instance().config();
    std::vector<MenuItem> list;
    const auto apply = [] { apply_audio_led(ScreenManager::instance().config()); };
    auto volume = MenuItem::Slider("Volume", &cfg.vol, 0, 100, 10, "%", "sound");
    volume.on_action = apply;
    list.push_back(std::move(volume));
    list.push_back(MenuItem::Toggle("Key Click", &cfg.click, "sound"));
    
    auto led_choice = MenuItem::Choice("LED Color", &cfg.led, {"Green", "Red", "Amber", "Off"}, "led");
    led_choice.on_action = apply;
    list.push_back(std::move(led_choice));

    auto trig_choice = MenuItem::Choice("LED Trigger", &cfg.led_trig, {"default-on", "heartbeat", "mmc0", "none"}, "gear");
    trig_choice.on_action = apply;
    list.push_back(std::move(trig_choice));

    list.push_back(MenuItem::Action("Test Beep", []() {
        ev3::Sound::play_tone(880, 200, -1, false);
        ScreenManager::instance().toast("Beep played");
    }, "exec"));
    set_items(std::move(list));
}

// ============================================================================
// PowerCpuScreen
// ============================================================================

PowerCpuScreen::PowerCpuScreen()
    : ListScreen("Power & CPU", false),
      last_refresh_(std::chrono::steady_clock::now()) {
    refresh_items();
}

void PowerCpuScreen::refresh_items() {
    auto& cfg = ScreenManager::instance().config();

    int32_t mv = ev3::Battery::voltage_mv();
    int32_t ma = ev3::Battery::current_ma();
    int32_t pct = ev3::Battery::percentage();

    std::string batt_str = "--";
    std::string cur_str = "--";
    if (mv > 0) {
        pct = std::clamp(pct, 0, 100);
        char volts_buf[16];
        std::snprintf(volts_buf, sizeof(volts_buf), "%.2f V", static_cast<double>(mv) / 1000.0);
        batt_str = (SettingsScreen::battery_unit() == "V")
                       ? (std::string(volts_buf) + " (" + std::to_string(pct) + "%)")
                       : (std::to_string(pct) + "% (" + std::string(volts_buf) + ")");
        cur_str = std::to_string(ma) + " mA";
    }

    std::string freq_str = "--";
    {
        std::ifstream fin("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
        unsigned long khz = 0;
        if (fin >> khz && khz > 0) {
            freq_str = std::to_string(khz / 1000UL) + " MHz";
        }
    }

    std::string temp_str = "--";
    {
        std::ifstream tin("/sys/class/thermal/thermal_zone0/temp");
        long mdeg = 0;
        if (tin >> mdeg && mdeg > 0) {
            char tbuf[24];
            std::snprintf(tbuf, sizeof(tbuf), "%.1f\xC2\xB0" "C", static_cast<double>(mdeg) / 1000.0);
            temp_str = tbuf;
        }
    }

    std::vector<std::string> available_govs;
    {
        std::ifstream av_in("/sys/devices/system/cpu/cpu0/cpufreq/scaling_available_governors");
        std::string g;
        while (av_in >> g) {
            if (!g.empty()) available_govs.push_back(g);
        }
    }
    if (available_govs.empty()) {
        available_govs = {"ondemand", "powersave", "performance", "userspace"};
    }

    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("Battery", batt_str, "power"));
    list.push_back(MenuItem::Info("Current", cur_str, "chip"));
    list.push_back(MenuItem::Info("CPU Freq", freq_str, "chip"));
    if (temp_str != "--") list.push_back(MenuItem::Info("Temp", temp_str, "info")); // only some kernels
    list.push_back(MenuItem::Choice("Battery Unit", &SettingsScreen::battery_unit(), {"%", "V"}, "power"));
    auto gov_choice = MenuItem::Choice("CPU Governor", &cfg.gov, available_govs, "chip");
    gov_choice.on_action = [this]() {
        apply_governor(ScreenManager::instance().config().gov);
        refresh_items();
    };
    list.push_back(std::move(gov_choice));
    list.push_back(MenuItem::Choice("Auto Poweroff", &cfg.auto_off, {"Never", "15 min", "30 min", "1 hr"}, "power"));
    set_items(std::move(list));
}

void PowerCpuScreen::on_tick() {
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_refresh_).count() >= 1000) {
        refresh_items();
        last_refresh_ = now;
    }
}

// ============================================================================
// StorageScreen
// ============================================================================

StorageScreen::StorageScreen()
    : ListScreen("Storage", false) {
    refresh_items();
}

void StorageScreen::refresh_items() {
    std::string root_str = format_statvfs_pair("/", false);
    std::string tmp_str = format_statvfs_pair("/tmp", true);

    std::string mmc_size = "--";
    {
        std::ifstream in("/sys/block/mmcblk0/size");
        unsigned long long sec = 0;
        if (in >> sec && sec > 0) {
            double gb = (sec * 512.0) / (1024.0 * 1024.0 * 1024.0);
            char b[24];
            std::snprintf(b, sizeof(b), "%.1f GB", gb);
            mmc_size = b;
        }
    }

    std::string ram_free = "--";
    {
        std::ifstream in("/proc/meminfo");
        std::string line;
        unsigned long free_kb = 0, total_kb = 0;
        while (std::getline(in, line)) {
            if (line.rfind("MemTotal:", 0) == 0) std::sscanf(line.c_str(), "MemTotal: %lu", &total_kb);
            else if (line.rfind("MemAvailable:", 0) == 0) std::sscanf(line.c_str(), "MemAvailable: %lu", &free_kb);
        }
        if (total_kb > 0) {
            char b[32];
            std::snprintf(b, sizeof(b), "%.0fMB / %.0fMB", (total_kb - free_kb) / 1024.0, total_kb / 1024.0);
            ram_free = b;
        }
    }

    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("SD Card", mmc_size, "disk"));
    list.push_back(MenuItem::Info("Root /", root_str, "folder"));
    list.push_back(MenuItem::Info("RAM Used", ram_free, "chip"));
    list.push_back(MenuItem::Info("Tmpfs /tmp", tmp_str, "folder"));
    list.push_back(MenuItem::Action("Sync Disks", []() {
        ::sync();
        ScreenManager::instance().toast("Disks synced");
    }, "reboot"));
    list.push_back(MenuItem::Action("Clean /var/log", [this]() {
        std::error_code ec;
        std::uintmax_t freed = 0;
        if (std::filesystem::is_directory("/var/log", ec)) {
            for (const auto& de : list_directory("/var/log")) {
                if (!de.is_regular_file(ec)) continue;
                std::string name = de.path().filename().string();
                std::string ext = de.path().extension().string();
                bool is_rotated = (ext == ".gz" || ext == ".old" || ext == ".xz" ||
                                   (ext.size() == 2 && ext[0] == '.' && ext[1] >= '0' && ext[1] <= '9'));
                if (!is_rotated && name.find(".log.") == std::string::npos) continue;
                auto sz = de.file_size(ec);
                if (!ec && std::filesystem::remove(de.path(), ec)) {
                    freed += sz;
                }
            }
        }
        char buf[32];
        if (freed >= 1024ULL * 1024ULL) {
            std::snprintf(buf, sizeof(buf), "%.1f MB freed", static_cast<double>(freed) / (1024.0 * 1024.0));
        } else if (freed >= 1024ULL) {
            std::snprintf(buf, sizeof(buf), "%llu KB freed", static_cast<unsigned long long>(freed / 1024ULL));
        } else {
            std::snprintf(buf, sizeof(buf), "%llu B freed", static_cast<unsigned long long>(freed));
        }
        ScreenManager::instance().toast(buf);
        refresh_items();
    }, "close"));
    set_items(std::move(list));
}

// ============================================================================
// SystemInfoScreen
// ============================================================================

SystemInfoScreen::SystemInfoScreen()
    : ListScreen("System Info", false),
      last_refresh_(std::chrono::steady_clock::now()) {
    refresh_items();
}

std::vector<std::string> SystemInfoScreen::read_dmesg_lines() const {
    std::vector<std::string> lines;
    int len = ::klogctl(10, nullptr, 0);
    if (len <= 0) len = 64 * 1024;
    if (len > 256 * 1024) len = 256 * 1024;
    std::string buf(static_cast<size_t>(len) + 1, '\0');
    int n = ::klogctl(3, buf.data(), len);
    if (n > 0) {
        buf.resize(static_cast<size_t>(n));
        std::istringstream iss(buf);
        std::string s;
        while (std::getline(iss, s)) {
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) {
                s.pop_back();
            }
            if (!s.empty()) {
                lines.push_back(std::move(s));
                if (lines.size() > 80) {
                    lines.erase(lines.begin());
                }
            }
        }
    }

    if (lines.empty()) {
        lines.emplace_back("(dmesg unavailable)");
    }
    return lines;
}

void SystemInfoScreen::refresh_items() {
    struct utsname u{};
    std::string kernel = "--";
    std::string arch = "--";
    if (::uname(&u) == 0) {
        if (u.release[0] != '\0') {
            kernel = u.release;
            // Clean up version string so it fits LCD: e.g. "7.3.1-g7d620b3398d4-dirty" -> "7.3.1"
            auto dash_pos = kernel.find('-');
            if (dash_pos != std::string::npos) {
                // If there's a git commit hash or dirty tag, truncate to base version or short hash
                kernel = kernel.substr(0, dash_pos);
            }
        }
        if (u.machine[0] != '\0') arch = u.machine;
    }

    std::string cpu_str = arch;
    {
        std::ifstream fin("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
        unsigned long khz = 0;
        if (fin >> khz && khz > 0) {
            cpu_str += " " + std::to_string(khz / 1000UL) + "MHz";
        }
    }

    std::string mem_str = "--";
    {
        std::ifstream minfo("/proc/meminfo");
        std::string key, unit;
        unsigned long kb = 0;
        unsigned long total_kb = 0, avail_kb = 0, free_kb = 0;
        while (minfo >> key >> kb >> unit) {
            if (key == "MemTotal:") total_kb = kb;
            else if (key == "MemAvailable:") avail_kb = kb;
            else if (key == "MemFree:") free_kb = kb;
        }
        if (total_kb > 0) {
            unsigned long rem_kb = (avail_kb > 0) ? avail_kb : free_kb;
            unsigned long total_mb = std::max(1UL, total_kb / 1024UL);
            unsigned long avail_mb = rem_kb / 1024UL;
            mem_str = std::to_string(avail_mb) + "/" + std::to_string(total_mb) + " MB free";
        }
    }

    std::string load_str = "--";
    {
        std::ifstream lin("/proc/loadavg");
        std::string l1, l5, l15;
        if (lin >> l1 >> l5 >> l15) {
            load_str = l1 + " " + l5 + " " + l15;
        }
    }

    std::string gw_str = "--";
    {
        std::ifstream rin("/proc/net/route");
        std::string line;
        std::getline(rin, line);
        while (std::getline(rin, line)) {
            std::istringstream iss(line);
            std::string iface, dest_hex, gw_hex;
            if (iss >> iface >> dest_hex >> gw_hex) {
                if (dest_hex == "00000000" && gw_hex != "00000000") {
                    unsigned long gw_raw = std::strtoul(gw_hex.c_str(), nullptr, 16);
                    struct in_addr addr{};
                    addr.s_addr = static_cast<in_addr_t>(gw_raw);
                    char buf[INET_ADDRSTRLEN]{};
                    if (::inet_ntop(AF_INET, &addr, buf, sizeof(buf))) {
                        gw_str = buf;
                        break;
                    }
                }
            }
        }
    }

    std::string dns_str = "--";
    {
        std::ifstream din("/etc/resolv.conf");
        std::string line;
        while (std::getline(din, line)) {
            std::istringstream iss(line);
            std::string key, val;
            if (iss >> key >> val && key == "nameserver") {
                dns_str = val;
                break;
            }
        }
    }

    std::string net_str = "none";
    {
        struct ifaddrs* ifaddr = nullptr;
        if (::getifaddrs(&ifaddr) == 0 && ifaddr != nullptr) {
            std::string summary;
            std::unordered_map<std::string, unsigned int> seen_flags;
            for (struct ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
                if (!ifa->ifa_name || (ifa->ifa_flags & IFF_LOOPBACK)) continue;
                seen_flags[ifa->ifa_name] |= ifa->ifa_flags;
            }
            for (const auto& kv : seen_flags) {
                if (!(kv.second & IFF_UP)) continue;
                if (!summary.empty()) summary += " ";
                summary += kv.first;
                summary += (kv.second & IFF_RUNNING) ? ":UP" : ":NO-CAR";
            }
            if (!summary.empty()) net_str = summary;
            ::freeifaddrs(ifaddr);
        }
    }

    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("Kernel", kernel, "info"));
    list.push_back(MenuItem::Info("CPU", cpu_str, "chip"));
    list.push_back(MenuItem::Info("Memory", mem_str, "chip"));
    list.push_back(MenuItem::Info("Load Avg", load_str, "proc"));
    list.push_back(MenuItem::Info("Uptime", format_uptime_mmss(), "info"));
    list.push_back(MenuItem::Info("Gateway", gw_str, "wifi"));
    list.push_back(MenuItem::Info("DNS", dns_str, "info"));
    list.push_back(MenuItem::Info("Net Flags", net_str, "link"));

    auto mods_nav = MenuItem::Nav("Kernel Modules", "gear");
    mods_nav.on_action = []() {
        ScreenManager::instance().push_screen(std::make_unique<KernelModulesScreen>());
    };
    list.push_back(std::move(mods_nav));

    list.push_back(MenuItem::Action("dmesg", [this]() {
        auto lines = read_dmesg_lines();
        ScreenManager::instance().push_screen(
            std::make_unique<ViewerScreen>("dmesg", std::move(lines), "live"));
    }, "file"));
    list.push_back(MenuItem::Action("Save report to SD card", [] {
        ScreenManager::instance().run_job("Saving the report. Do not remove the card", [] {
            return std::string(std::system("ev3net report >/dev/null 2>&1") == 0
                                   ? "The report is saved as EV3REPORT.TXT. Switch the brick off before you remove the card."
                                   : "The report could not be saved to the card");
        });
    }, "disk"));

    set_items(std::move(list));
}

void SystemInfoScreen::on_tick() {
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_refresh_).count() >= 1000) {
        refresh_items();
        last_refresh_ = now;
    }
}

// ============================================================================
// KernelModulesScreen
// ============================================================================

KernelModulesScreen::KernelModulesScreen()
    : ListScreen("Kernel Modules", false) {
    refresh_items();
}

void KernelModulesScreen::refresh_items() {
    struct ModInfo {
        std::string name;
        bool loadable{false};
        int refcnt{0};
    };
    std::unordered_map<std::string, ModInfo> mod_map;

    {
        std::ifstream in("/proc/modules");
        std::string line;
        while (std::getline(in, line)) {
            std::istringstream iss(line);
            std::string name;
            unsigned long size = 0;
            int refcnt = 0;
            if (iss >> name >> size >> refcnt) {
                mod_map[name] = {name, true, refcnt};
            }
        }
    }

    {
        std::error_code ec;
        if (std::filesystem::is_directory("/sys/module", ec)) {
            for (const auto& de : list_directory("/sys/module")) {
                if (!de.is_directory(ec)) continue;
                std::string name = de.path().filename().string();
                if (mod_map.find(name) != mod_map.end()) continue;
                bool has_initstate = std::filesystem::exists(de.path() / "initstate", ec);
                mod_map[name] = {name, has_initstate, 0};
            }
        }
    }

    std::vector<ModInfo> mods;
    mods.reserve(mod_map.size());
    for (auto& kv : mod_map) {
        mods.push_back(std::move(kv.second));
    }
    std::sort(mods.begin(), mods.end(), [](const ModInfo& a, const ModInfo& b) {
        if (a.loadable != b.loadable) return a.loadable > b.loadable;
        return a.name < b.name;
    });

    std::vector<MenuItem> list;
    list.reserve(mods.size());
    for (const auto& m : mods) {
        if (m.loadable) {
            list.push_back(MenuItem::Info(m.name, "ko:" + std::to_string(m.refcnt), "exec"));
        } else {
            list.push_back(MenuItem::Info(m.name, "[built-in]", "chip"));
        }
    }

    if (list.empty()) {
        list.push_back(MenuItem::Info("(no modules)", "", "file"));
    }

    set_items(std::move(list));
}

} // namespace ev3menu
