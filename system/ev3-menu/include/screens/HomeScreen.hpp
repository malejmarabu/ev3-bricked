#ifndef EV3_MENU_HOME_SCREEN_HPP
#define EV3_MENU_HOME_SCREEN_HPP

#include "ListScreen.hpp"
#include <chrono>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>
#include <sys/types.h>

namespace ev3menu {

/**
 * @brief Top-level Main Menu screen matching the v7 hardware spec.
 */
class HomeScreen : public ListScreen {
public:
    HomeScreen();

    void draw(Canvas& canvas) override;
};

/**
 * @brief Executable/script launcher screen ("Programs").
 */
class ProgramsScreen : public ListScreen {
public:
    // Without folders: the programs of the user and an entry for the samples
    explicit ProgramsScreen(std::string title = "Programs", std::vector<std::filesystem::path> folders = {});

private:
    void refresh_programs();
    std::vector<std::filesystem::path> folders_;
};

struct ProcEntry {
    pid_t pid{0};
    std::string name;
    double cpu_pct{0.0};
    char state{'?'};
    std::string rss_str;
    std::string user;
};

/**
 * @brief Live process monitor ("Processes") reading /proc.
 */
class ProcessesScreen : public ListScreen {
public:
    ProcessesScreen();
    void on_tick() override;
    bool needs_periodic_redraw() const override { return true; }

private:
    void refresh_processes();

    std::vector<ProcEntry> procs_;
    std::unordered_map<pid_t, unsigned long long> prev_proc_ticks_;
    unsigned long long prev_total_ticks_{0};
    std::chrono::steady_clock::time_point last_refresh_;
};

/**
 * @brief Process inspection and signal (SIGTERM / SIGKILL) screen.
 */
class ProcessDetailScreen : public ListScreen {
public:
    explicit ProcessDetailScreen(ProcEntry proc);
    void on_tick() override;
    bool needs_periodic_redraw() const override { return true; }

private:
    void refresh_details();
    void send_signal_to_proc(int sig, const char* toast_msg);
    ProcEntry proc_;
    std::chrono::steady_clock::time_point last_refresh_;
};

} // namespace ev3menu

#endif // EV3_MENU_HOME_SCREEN_HPP
