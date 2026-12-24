#include "screens/HomeScreen.hpp"
#include "screens/FileBrowserScreen.hpp"
#include "screens/HardwareScreen.hpp"
#include "screens/NetworkScreen.hpp"
#include "screens/RunnerScreen.hpp"
#include "screens/SettingsScreen.hpp"
#include "Files.hpp"
#include "ScreenManager.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <pwd.h>
#include <signal.h>
#include <sstream>
#include <system_error>
#include <unistd.h>

namespace ev3menu {

namespace {

bool is_numeric_dir(const std::string& s) {
    if (s.empty()) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

unsigned long long read_total_cpu_ticks() {
    std::ifstream in("/proc/stat");
    std::string cpu_lbl;
    unsigned long long user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0;
    if (in >> cpu_lbl >> user >> nice >> sys >> idle >> iowait >> irq >> softirq) {
        return user + nice + sys + idle + iowait + irq + softirq;
    }
    return 0;
}

std::string read_proc_user(const std::filesystem::path& proc_dir) {
    std::ifstream status_in(proc_dir / "status");
    std::string line;
    while (std::getline(status_in, line)) {
        if (line.rfind("Uid:", 0) == 0) {
            std::istringstream iss(line.substr(4));
            uid_t ruid = 0;
            if (iss >> ruid) {
                if (struct passwd* pw = ::getpwuid(ruid)) {
                    return pw->pw_name;
                }
                return std::to_string(ruid);
            }
            break;
        }
    }
    return "--";
}

} // namespace

// ============================================================================
// HomeScreen
// ============================================================================

HomeScreen::HomeScreen()
    : ListScreen("Main Menu", true) {
    std::vector<MenuItem> list;
    auto add_nav = [&](std::string label, std::string icon, std::function<void()> fn) {
        auto item = MenuItem::Nav(std::move(label), std::move(icon));
        item.on_action = std::move(fn);
        list.push_back(std::move(item));
    };

    add_nav("Programs", "exec", []() {
        ScreenManager::instance().push_screen(std::make_unique<ProgramsScreen>());
    });
    add_nav("File Browser", "folder", []() {
        ScreenManager::instance().push_screen(std::make_unique<FileBrowserScreen>());
    });
    add_nav("Port View", "chip", []() {
        ScreenManager::instance().push_screen(std::make_unique<HardwareScreen>());
    });
    add_nav("Network", "wifi", []() {
        ScreenManager::instance().push_screen(std::make_unique<NetworkScreen>());
    });
    add_nav("Processes", "proc", []() {
        ScreenManager::instance().push_screen(std::make_unique<ProcessesScreen>());
    });
    add_nav("Settings", "gear", []() {
        ScreenManager::instance().push_screen(std::make_unique<SettingsScreen>());
    });

    set_items(std::move(list));
}

void HomeScreen::draw(Canvas& canvas) {
    // Centered "Main Menu" header matching v7 spec
    int tw = canvas.measure_text(title_);
    canvas.text(title_, (LCD_WIDTH - tw) >> 1, 13, true);
    canvas.rect(0, 22, LCD_WIDTH, 1, true);

    constexpr int row_h = 14;
    constexpr int list_top = 26;
    constexpr int vis_rows = 6;
    const int total_items = static_cast<int>(items_.size());

    if (selected_idx_ < top_visible_idx_) top_visible_idx_ = selected_idx_;
    if (selected_idx_ >= top_visible_idx_ + vis_rows) top_visible_idx_ = selected_idx_ - vis_rows + 1;
    if (top_visible_idx_ > std::max(0, total_items - vis_rows)) {
        top_visible_idx_ = std::max(0, total_items - vis_rows);
    }

    constexpr int content_w = 174;
    for (int r = 0; r < vis_rows; ++r) {
        int idx = top_visible_idx_ + r;
        if (idx >= total_items) break;

        const auto& it = items_[idx];
        int ry = list_top + r * row_h;
        int text_y = ry + 3;

        if (idx == selected_idx_) {
            canvas.round_rect(3, ry, content_w - 2, row_h - 1, 2, true);
        }

        int left_x = 7;
        if (!it.icon.empty()) {
            canvas.icon7(it.icon, 6, ry + 3, true);
            left_x = 16;
        }

        int right_w = canvas.measure_text(">") + 7;
        canvas.text(">", content_w - right_w + 3, text_y, true);

        int max_label_w = content_w - right_w - left_x - 2;
        canvas.text(it.label, left_x, text_y, true, max_label_w);
    }
}

// ============================================================================
// ProgramsScreen
// ============================================================================

static constexpr const char* kSamples = "/home/root/bricked/samples";

ProgramsScreen::ProgramsScreen(std::string title, std::vector<std::filesystem::path> folders)
    : ListScreen(std::move(title), false), folders_(std::move(folders)) {
    refresh_programs();
}

void ProgramsScreen::refresh_programs() {
    struct ProgItem {
        std::string name;
        std::filesystem::path path;
    };
    std::vector<ProgItem> found, folders;

    std::error_code ec;
    const bool top = folders_.empty();
    if (top) folders_ = {"/home/root/bricked/programs", "/home/root"};
    for (const auto& dir : folders_) {
        if (!std::filesystem::is_directory(dir, ec)) continue;
        for (const auto& de : list_directory(dir)) {
            if (!top && de.is_directory(ec)) folders.push_back({de.path().filename().string(), de.path()});
            if (!de.is_regular_file(ec)) continue;
            std::string name = de.path().filename().string();
            if (name.empty() || name[0] == '.') continue;
            std::string ext = de.path().extension().string();
            auto perms = de.status(ec).permissions();
            bool has_exec = !ec &&
                            ((perms & (std::filesystem::perms::owner_exec |
                                       std::filesystem::perms::group_exec |
                                       std::filesystem::perms::others_exec)) !=
                             std::filesystem::perms::none);
            if (ext == ".jar" || ext == ".sh" || ext == ".py" || has_exec) {
                found.push_back({name, de.path()});
            }
        }
    }

    std::sort(found.begin(), found.end(), [](const ProgItem& a, const ProgItem& b) {
        return a.name < b.name;
    });

    std::sort(folders.begin(), folders.end(), [](const ProgItem& a, const ProgItem& b) { return a.name < b.name; });

    std::vector<MenuItem> list;
    for (const auto& f : folders)
        list.push_back(MenuItem::Action(f.name, [name = f.name, path = f.path]() {
            ScreenManager::instance().push_screen(
                std::make_unique<ProgramsScreen>(name, std::vector<std::filesystem::path>{path}));
        }, "folder", ">"));
    if (found.empty() && folders.empty()) {
        list.push_back(MenuItem::Info("(no programs found)", "", "folder"));
    } else {
        list.reserve(found.size());
        for (const auto& p : found) {
            list.push_back(MenuItem::Action(
                p.name,
                [name = p.name, path = p.path]() {
                    ScreenManager::instance().push_screen(
                        std::make_unique<RunnerScreen>(name, path));
                },
                "exec"));
        }
    }
    if (top && std::filesystem::is_directory(kSamples, ec))
        list.push_back(MenuItem::Action("Samples", []() {
            ScreenManager::instance().push_screen(std::make_unique<ProgramsScreen>(
                "Samples", std::vector<std::filesystem::path>{kSamples}));
        }, "folder", ">"));
    set_items(std::move(list));
}

// ============================================================================
// ProcessesScreen
// ============================================================================

ProcessesScreen::ProcessesScreen()
    : ListScreen("Processes", false),
      last_refresh_(std::chrono::steady_clock::now()) {
    refresh_processes();
}

void ProcessesScreen::refresh_processes() {
    procs_.clear();
    std::error_code ec;
    long page_sz = ::sysconf(_SC_PAGESIZE);
    if (page_sz <= 0) page_sz = 4096;

    unsigned long long total_ticks = read_total_cpu_ticks();
    unsigned long long dt = (prev_total_ticks_ > 0 && total_ticks > prev_total_ticks_)
                                ? (total_ticks - prev_total_ticks_)
                                : 0;
    std::unordered_map<pid_t, unsigned long long> next_proc_ticks;

    for (const auto& de : list_directory("/proc")) {
        std::string pid_str = de.path().filename().string();
        if (!is_numeric_dir(pid_str)) continue;

        pid_t pid = static_cast<pid_t>(std::atoi(pid_str.c_str()));
        std::ifstream stat_in(de.path() / "stat");
        std::string line;
        if (!std::getline(stat_in, line)) continue;

        auto lparen = line.find('(');
        auto rparen = line.rfind(')');
        if (lparen == std::string::npos || rparen == std::string::npos || rparen <= lparen) continue;

        ProcEntry entry;
        entry.pid = pid;
        entry.name = line.substr(lparen + 1, rparen - lparen - 1);

        std::istringstream iss(line.substr(rparen + 2));
        std::string tok;
        unsigned long long utime = 0, stime = 0;
        for (int idx = 0; idx <= 12 && (iss >> tok); ++idx) {
            if (idx == 0 && !tok.empty()) entry.state = tok[0];
            if (idx == 11) utime = std::strtoull(tok.c_str(), nullptr, 10);
            if (idx == 12) stime = std::strtoull(tok.c_str(), nullptr, 10);
        }
        unsigned long long proc_ticks = utime + stime;
        next_proc_ticks[pid] = proc_ticks;

        if (dt > 0) {
            auto prev_it = prev_proc_ticks_.find(pid);
            if (prev_it != prev_proc_ticks_.end() && proc_ticks >= prev_it->second) {
                entry.cpu_pct = std::clamp(
                    (static_cast<double>(proc_ticks - prev_it->second) * 100.0) / static_cast<double>(dt),
                    0.0, 100.0);
            }
        }

        // Read RSS from /proc/<pid>/statm
        std::ifstream statm_in(de.path() / "statm");
        unsigned long long sz_pages = 0, rss_pages = 0;
        if (statm_in >> sz_pages >> rss_pages) {
            double mb = static_cast<double>(rss_pages * static_cast<unsigned long long>(page_sz)) / (1024.0 * 1024.0);
            char rbuf[24];
            std::snprintf(rbuf, sizeof(rbuf), "%.1fMB", mb);
            entry.rss_str = rbuf;
        } else {
            entry.rss_str = "--";
        }
        entry.user = read_proc_user(de.path());
        procs_.push_back(std::move(entry));
    }

    prev_proc_ticks_ = std::move(next_proc_ticks);
    prev_total_ticks_ = total_ticks;

    std::sort(procs_.begin(), procs_.end(), [](const ProcEntry& a, const ProcEntry& b) {
        return a.pid < b.pid;
    });

    std::vector<MenuItem> list;
    if (procs_.empty()) {
        list.push_back(MenuItem::Info("(no processes)", "", "proc"));
    } else {
        list.reserve(procs_.size());
        for (const auto& p : procs_) {
            char cpu_buf[16];
            std::snprintf(cpu_buf, sizeof(cpu_buf), "%.1f%%", p.cpu_pct);
            list.push_back(MenuItem::Action(
                std::to_string(p.pid) + " " + p.name,
                [p]() {
                    ScreenManager::instance().push_screen(
                        std::make_unique<ProcessDetailScreen>(p));
                },
                "proc",
                cpu_buf));
        }
    }
    set_items(std::move(list));
}

void ProcessesScreen::on_tick() {
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_refresh_).count() >= 1500) {
        refresh_processes();
        last_refresh_ = now;
    }
}

// ============================================================================
// ProcessDetailScreen
// ============================================================================

ProcessDetailScreen::ProcessDetailScreen(ProcEntry proc)
    : ListScreen(proc.name, false),
      proc_(std::move(proc)),
      last_refresh_(std::chrono::steady_clock::now()) {
    refresh_details();
}

void ProcessDetailScreen::refresh_details() {
    // Check if process still exists
    std::string pid_dir = "/proc/" + std::to_string(proc_.pid);
    if (::access(pid_dir.c_str(), F_OK) != 0) {
        std::vector<MenuItem> list;
        list.push_back(MenuItem::Info("Status", "Process Exited", "info"));
        set_items(std::move(list));
        return;
    }

    // Read live state & status
    std::ifstream stat_in(pid_dir + "/stat");
    std::string stat_line;
    if (std::getline(stat_in, stat_line)) {
        auto rparen = stat_line.rfind(')');
        if (rparen != std::string::npos && rparen + 2 < stat_line.size()) {
            proc_.state = stat_line[rparen + 2];
        }
    }

    // Read live memory
    std::ifstream statm_in(pid_dir + "/statm");
    unsigned long long size_pages = 0, rss_pages = 0;
    if (statm_in >> size_pages >> rss_pages) {
        long page_sz = ::sysconf(_SC_PAGESIZE);
        if (page_sz <= 0) page_sz = 4096;
        unsigned long long bytes = rss_pages * static_cast<unsigned long long>(page_sz);
        char rss_buf[32];
        if (bytes >= 1024ULL * 1024ULL) {
            std::snprintf(rss_buf, sizeof(rss_buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        } else {
            std::snprintf(rss_buf, sizeof(rss_buf), "%llu KB", bytes / 1024ULL);
        }
        proc_.rss_str = rss_buf;
    }

    char cpu_buf[16];
    std::snprintf(cpu_buf, sizeof(cpu_buf), "%.1f%%", proc_.cpu_pct);

    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("PID", std::to_string(proc_.pid), "info"));
    list.push_back(MenuItem::Info("State", proc_.state == 'R' ? "Running" : (proc_.state == 'Z' ? "Zombie" : "Sleeping"), "proc"));
    list.push_back(MenuItem::Info("CPU", cpu_buf, "chip"));
    list.push_back(MenuItem::Info("RSS", proc_.rss_str, "chip"));
    list.push_back(MenuItem::Info("User", proc_.user, "info"));

    list.push_back(MenuItem::Action("Send SIGTERM", [this]() {
        send_signal_to_proc(SIGTERM, "SIGTERM sent");
    }, "close"));

    list.push_back(MenuItem::Action("Send SIGKILL", [this]() {
        ScreenManager::instance().open_confirm("Kill " + proc_.name + "?", [this]() {
            send_signal_to_proc(SIGKILL, "SIGKILL sent");
        });
    }, "power"));

    set_items(std::move(list));
}

void ProcessDetailScreen::on_tick() {
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_refresh_).count() >= 1000) {
        refresh_details();
        last_refresh_ = now;
    }
}

void ProcessDetailScreen::send_signal_to_proc(int sig, const char* toast_msg) {
    if (proc_.pid > 1) {
        ::kill(proc_.pid, sig);
    }
    ScreenManager::instance().toast(toast_msg);
    ScreenManager::instance().pop_screen();
}

} // namespace ev3menu
