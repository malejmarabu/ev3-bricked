#ifndef EV3_MENU_PROGRAM_WATCH_HPP
#define EV3_MENU_PROGRAM_WATCH_HPP

#include "Files.hpp"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/types.h>
#include <vector>

namespace ev3menu {

// Finds out from the outside what a program that says nothing is doing.
class ProgramWatch {
public:
    using Clock = std::chrono::steady_clock;

    explicit ProgramWatch(pid_t pid = 0, std::string display = "/dev/fb0") : pid_(pid), display_(std::move(display)) {}

    // Has the program taken the display? Libraries map it into the memory and close the file.
    bool has_display() const {
        for (const pid_t p : pids_.empty() ? std::vector{pid_} : pids_) {
            const std::filesystem::path base = "/proc/" + std::to_string(p);
            std::ifstream maps(base / "maps");
            for (std::string line; std::getline(maps, line);)
                if (line.ends_with(display_)) return true;
            std::error_code ec;
            for (const auto& entry : list_directory(base / "fd"))
                if (std::filesystem::read_symlink(entry.path(), ec) == display_) return true;
        }
        return false;
    }

    // Loading keeps the processor or the card busy. A program that has begun its work mostly
    // waits: for time, a sensor, a motor or a button. Call it often, true stays true.
    bool is_loaded(Clock::time_point now) {
        if (loaded_ || pid_ <= 0) return loaded_;
        if (since_ != Clock::time_point{} && now - since_ < kWindow) {
            reads_ |= sample(pid_).state == 'D';
            return false;
        }
        // jrun and other scripts start more processes
        pids_.clear();
        long cpu = 0;
        for (const auto& entry : list_directory("/proc")) {
            const pid_t p = std::atoi(entry.path().filename().c_str());
            if (p <= 0) continue;
            const Sample s = sample(p);
            if (s.group != pid_) continue;
            pids_.push_back(p);
            cpu += s.cpu;
            reads_ |= s.state == 'D';
        }
        const long limit = std::chrono::duration_cast<std::chrono::milliseconds>(now - since_).count() * 3 / 100; // 30 % in ticks of 10 ms
        loaded_ = since_ != Clock::time_point{} && !pids_.empty() && !reads_ && cpu - cpu_ < limit;
        since_ = now;
        cpu_ = cpu;
        reads_ = false;
        return loaded_;
    }

private:
    static constexpr std::chrono::milliseconds kWindow{600};
    struct Sample { char state{0}; pid_t group{0}; long cpu{0}; };

    static Sample sample(pid_t p) {
        std::ifstream in("/proc/" + std::to_string(p) + "/stat");
        std::string line, skip;
        Sample s;
        if (!std::getline(in, line) || line.rfind(')') == std::string::npos) return s;
        long parent = 0, user = 0, system = 0;
        // after the name: state, parent, group, 8 other numbers, time in the program and in the kernel
        if (std::sscanf(line.c_str() + line.rfind(')') + 1, " %c %ld %d %*d %*d %*d %*u %*u %*u %*u %*u %ld %ld",
                        &s.state, &parent, &s.group, &user, &system) != 5) return {};
        s.cpu = user + system;
        return s;
    }

    pid_t pid_;
    std::string display_;
    std::vector<pid_t> pids_;
    Clock::time_point since_{};
    long cpu_{0};
    bool reads_{false}, loaded_{false};
};

} // namespace ev3menu

#endif // EV3_MENU_PROGRAM_WATCH_HPP
