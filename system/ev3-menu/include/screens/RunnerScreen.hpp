#ifndef EV3_MENU_RUNNER_SCREEN_HPP
#define EV3_MENU_RUNNER_SCREEN_HPP

#include "ProgramWatch.hpp"
#include "Screen.hpp"
#include <chrono>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>
#include <sys/types.h>

namespace ev3menu {

// Runs a program and shows its output.
class RunnerScreen : public Screen {
public:
    explicit RunnerScreen(std::string program_name,
                          std::filesystem::path program_path = {});
    // Shows a program that a computer has started through ev3link.
    RunnerScreen(std::string program_name, pid_t pid);
    // Name and process of a program that ev3link runs now, 0 when there is none
    static pid_t remote_program(std::string& name);
    bool is_remote() const { return remote_; }
    ~RunnerScreen() override;

    RunnerScreen(const RunnerScreen&) = delete;
    RunnerScreen& operator=(const RunnerScreen&) = delete;

    const std::string& title() const override { return program_name_; }
    void draw(Canvas& canvas) override;
    bool on_key(Key key) override;
    bool on_key_hold(Key key, int hold_ms) override;
    bool on_key_release(Key key) override;
    void on_tick() override;
    bool is_running_program() const override { return !exited_; }
    bool needs_periodic_redraw() const override { return !exited_; }

private:
    void start_process();
    void stop_process(bool send_signal);
    void cleanup_hardware();
    void poll_output();
    void watch_display();
    void drain_output(size_t budget);
    void ended(int status);
    void append_line(const std::string& line);

    std::string program_name_;
    std::filesystem::path program_path_;

    std::chrono::steady_clock::time_point start_time_;
    std::chrono::steady_clock::time_point end_time_;

    // Child process state (real execution)
    pid_t pid_{0};
    int pipe_fd_{-1};
    bool remote_{false}; // ev3link is the parent
    std::string partial_line_;
    bool exited_{false};
    int exit_code_{0};
    bool is_graphics_{false};
    bool has_drawn_once_{false};
    // The program has the display but the picture is still ours. After a moment we draw again.
    std::chrono::steady_clock::time_point display_taken_{};
    bool display_unused_{false};
    ProgramWatch watch_;

    // Console log
    std::deque<std::string> log_lines_;
    int scroll_offset_{0};
    bool has_started_activity_{false};

    // Hold-to-kill state
    bool escape_held_{false};
    bool escape_sigint_sent_{false};
    std::chrono::steady_clock::time_point escape_press_time_{};
};

} // namespace ev3menu

#endif // EV3_MENU_RUNNER_SCREEN_HPP
