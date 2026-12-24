#include "screens/RunnerScreen.hpp"
#include "Files.hpp"
#include "launch.hpp"
#include "ScreenManager.hpp"
#include "ev3/motor.hpp"
#include "ev3/sound.hpp"
#include "ev3/ui.hpp"
#include "screens/SettingsScreen.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <signal.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace ev3menu {

namespace {

// Output read per tick. Without a limit a program that prints faster than we
// read would keep the UI thread in the read loop forever.
constexpr size_t kOutputPerTick = 8 * 1024;
// Enough for everything a finished program can have left in the pipe.
constexpr size_t kPipeCapacity = 64 * 1024;
// Text without a newline is split here so that it cannot eat all memory.
constexpr size_t kMaxPartialLine = 1024;

// ev3link and the menu tell each other here which program has the motors and the display.
constexpr const char* kProgramFile = "/run/ev3/program";
constexpr const char* kProgramSocket = "/run/ev3/program.sock";

constexpr int kInterruptMs = 1000; // how long Back must be held to ask the program to end
constexpr int kKillMs = 3000;      // and to end it

} // namespace

RunnerScreen::RunnerScreen(std::string program_name, std::filesystem::path program_path)
    : program_name_(std::move(program_name)),
      program_path_(std::move(program_path)),
      start_time_(std::chrono::steady_clock::now()),
      end_time_(start_time_) {
    if (program_path_.empty()) {
        std::error_code ec;
        const std::filesystem::path candidate_dirs[] = {
            "/home/root/bricked/programs",
            "/home/root"
        };
        for (const auto& d : candidate_dirs) {
            std::filesystem::path p = d / program_name_;
            if (std::filesystem::exists(p, ec)) {
                program_path_ = p;
                break;
            }
        }
    }
    start_process();
}

RunnerScreen::RunnerScreen(std::string program_name, pid_t pid)
    : program_name_(std::move(program_name)),
      start_time_(std::chrono::steady_clock::now()),
      end_time_(start_time_),
      pid_(pid),
      remote_(true),
      watch_(pid) {
    pipe_fd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::strncpy(a.sun_path, kProgramSocket, sizeof(a.sun_path) - 1);
    if (::connect(pipe_fd_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        ::close(pipe_fd_);
        pipe_fd_ = -1;
    }
}

pid_t RunnerScreen::remote_program(std::string& name) {
    std::ifstream file(kProgramFile);
    pid_t pid = 0;
    if (!(file >> pid) || pid <= 1) return 0;
    file.ignore();
    std::getline(file, name);
    return ::kill(pid, 0) == 0 ? pid : 0;
}

RunnerScreen::~RunnerScreen() {
    if (remote_) {
        if (pipe_fd_ >= 0) ::close(pipe_fd_);
        return;
    }
    stop_process(true);
    cleanup_hardware();
}

void RunnerScreen::cleanup_hardware() {
    apply_audio_led(ScreenManager::instance().config());
    apply_governor(ScreenManager::instance().config().gov);
    if (remote_) return; // ev3link does the rest
    ::unlink(kProgramFile);
    ev3::Sound::stop();
    // The next program shall not find the direction, the ramps or the position of this one.
    for (const ev3::Port p : {ev3::Port::A, ev3::Port::B, ev3::Port::C, ev3::Port::D}) ev3::Motor(p).reset();

    // Ensure no user program leaves an input port stuck in ev3-analog / nxt-i2c / raw mode
    std::error_code ec;
    if (std::filesystem::is_directory("/sys/class/lego-port", ec)) {
        for (const auto& de : list_directory("/sys/class/lego-port")) {
            std::ifstream addr_in(de.path() / "address");
            std::string addr;
            if (!(addr_in >> addr) || addr.find(":in") == std::string::npos) continue;
            std::ifstream mode_in(de.path() / "mode");
            std::string mode;
            if ((mode_in >> mode) && mode != "auto") {
                std::ofstream mode_out(de.path() / "mode");
                if (mode_out.is_open()) mode_out << "auto\n";
            }
        }
    }
}

void RunnerScreen::start_process() {
    std::error_code ec;
    if (program_path_.empty() || !std::filesystem::is_regular_file(program_path_, ec)) {
        exited_ = true;
        exit_code_ = 127;
        end_time_ = std::chrono::steady_clock::now();
        append_line("Error: file not found");
        return;
    }

    // Full speed from the start, the other governors react too late for the runtimes.
    apply_governor("performance");

    // C and C++ write every line at once only to a terminal. Without it the lines would wait for the end.
    int fds[2];
    if (!launch::terminal(fds)) {
        exited_ = true;
        exit_code_ = 127;
        end_time_ = std::chrono::steady_clock::now();
        append_line(std::string("no terminal: ") + std::strerror(errno));
        return;
    }

    pid_t child = ::fork();
    if (child == 0) {
        ::setpgid(0, 0);
        ::dup2(fds[1], STDOUT_FILENO);
        ::dup2(fds[1], STDERR_FILENO);
        ::setenv("TERM", "dumb", 1);

        int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::close(devnull);
        }

        launch::exec(launch::command(program_path_.string()));
    } else if (child > 0) {
        ::close(fds[1]);
        int flags = ::fcntl(fds[0], F_GETFL, 0);
        if (flags >= 0) {
            ::fcntl(fds[0], F_SETFL, flags | O_NONBLOCK);
        }
        ::setpgid(child, child);
        pid_ = child;
        watch_ = ProgramWatch(child);
        pipe_fd_ = fds[0];
        std::ofstream(kProgramFile) << pid_ << '\t' << program_name_ << '\n';
        return;
    }

    int err = errno;
    ::close(fds[0]);
    ::close(fds[1]);
    exited_ = true;
    exit_code_ = 127;
    end_time_ = std::chrono::steady_clock::now();
    append_line(std::string("fork failed: ") + std::strerror(err));
}

void RunnerScreen::stop_process(bool send_signal) {
    if (pipe_fd_ >= 0) {
        ::close(pipe_fd_);
        pipe_fd_ = -1;
    }
    if (remote_ && !exited_) {
        // ev3link takes care of the end
        if (send_signal) ::kill(-pid_, SIGKILL);
        exited_ = true;
        end_time_ = std::chrono::steady_clock::now();
        cleanup_hardware();
    }
    if (pid_ > 0 && !exited_) {
        if (send_signal) {
            ::kill(-pid_, SIGTERM);
        }
        int status = 0;
        if (::waitpid(pid_, &status, WNOHANG) == 0 && send_signal) {
            // Give JVM/program up to 300ms to run shutdown hooks cleanly
            for (int i = 0; i < 15; ++i) {
                usleep(20000);
                if (::waitpid(pid_, &status, WNOHANG) != 0) {
                    goto reaped;
                }
            }
            ::kill(-pid_, SIGKILL);
            ::waitpid(pid_, &status, 0);
        }
    reaped:
        exited_ = true;
        end_time_ = std::chrono::steady_clock::now();
    }
    if (is_graphics_) {
        is_graphics_ = false;
        ScreenManager::instance().set_lcd_suspended(false);
    }
}

void RunnerScreen::append_line(const std::string& line) {
    if (!line.empty()) {
        has_started_activity_ = true;
    }
    // Word-wrap / character-wrap long lines to fit full LCD width (178px, 6px per char -> ~28 chars)
    constexpr size_t kMaxCharsPerLine = 28;
    if (line.size() <= kMaxCharsPerLine) {
        log_lines_.push_back(line);
    } else {
        size_t offset = 0;
        while (offset < line.size()) {
            log_lines_.push_back(line.substr(offset, kMaxCharsPerLine));
            offset += kMaxCharsPerLine;
        }
    }
    constexpr size_t kMaxKeep = 256;
    while (log_lines_.size() > kMaxKeep) {
        log_lines_.pop_front();
    }
}

void RunnerScreen::drain_output(size_t budget) {
    if (pipe_fd_ >= 0) {
        char buf[512];
        ssize_t n = -1;
        while (budget > 0 && (n = ::read(pipe_fd_, buf, std::min(budget, sizeof(buf)))) > 0) {
            budget -= static_cast<size_t>(n);
            for (ssize_t i = 0; i < n; ++i) {
                char ch = buf[i];
                if (ch == '\n') {
                    append_line(partial_line_);
                    partial_line_.clear();
                } else if (ch != '\r') {
                    partial_line_.push_back(ch);
                    if (partial_line_.size() >= kMaxPartialLine) {
                        append_line(partial_line_);
                        partial_line_.clear();
                    }
                }
            }
        }
        if (n == 0 || (n < 0 && errno == EIO)) { // a terminal ends with an error
            // ev3link writes the exit code after a zero byte
            if (const auto end = partial_line_.rfind('\0'); remote_ && end != std::string::npos) {
                exit_code_ = std::atoi(partial_line_.c_str() + end + 1);
                partial_line_.resize(end);
            }
            if (!partial_line_.empty()) {
                append_line(partial_line_);
                partial_line_.clear();
            }
            ::close(pipe_fd_);
            pipe_fd_ = -1;
        }
    }
}

// The menu must not draw over a program, and the "Starting..." window must go away. Only the menu and
// the program draw, so a picture that is not the last one of the menu comes from the program.
void RunnerScreen::watch_display() {
    if (!has_drawn_once_) return;
    auto& manager = ScreenManager::instance();
    const auto now = std::chrono::steady_clock::now();
    const bool waiting = display_taken_ != std::chrono::steady_clock::time_point{};
    if (is_graphics_ && !waiting) return;

    const uint64_t picture = ScreenManager::read_fb0_hash();
    if (picture && manager.last_fb_hash() && picture != manager.last_fb_hash()) {
        display_taken_ = {};
        is_graphics_ = true;
    } else if (waiting) {
        if (now - display_taken_ < std::chrono::milliseconds(700)) return;
        display_taken_ = {};
        display_unused_ = true; // it shows its text until something is drawn
        is_graphics_ = false;
    } else if (!display_unused_ && watch_.has_display()) {
        // Stop at once: a program that draws only one picture would lose it under ours.
        display_taken_ = now;
        is_graphics_ = true;
    } else {
        return;
    }
    manager.set_lcd_suspended(is_graphics_);
}

void RunnerScreen::poll_output() {
    drain_output(kOutputPerTick);

    if (pid_ > 0 && !exited_) {
        watch_display();

        int status = 0;
        if (remote_) {
            if (pipe_fd_ < 0) ended(exit_code_ > 128 ? exit_code_ - 128 : exit_code_ << 8);
        } else if (::waitpid(pid_, &status, WNOHANG) == pid_) {
            ::kill(-pid_, SIGKILL); // what it has started in the background could still drive the motors
            drain_output(kPipeCapacity); // show the rest before the exit line
            ended(status);
        }
    }
}

void RunnerScreen::ended(int status) {
    exited_ = true;
    end_time_ = std::chrono::steady_clock::now();
    if (escape_held_) {
        escape_held_ = false;
        ScreenManager::instance().consume_held_key();
    }
    // Immediate hardware safety: stop all active motors, sound, and reset LED as soon as process terminates
    cleanup_hardware();
    if (is_graphics_) {
        is_graphics_ = false;
        ScreenManager::instance().set_lcd_suspended(false);
    }
    if (WIFEXITED(status)) {
        exit_code_ = WEXITSTATUS(status);
        append_line("[exit " + std::to_string(exit_code_) + "]");
        ScreenManager::instance().toast(
            exit_code_ == 0 ? "Done (exit 0)" : ("Error (exit " + std::to_string(exit_code_) + ")"));
    } else if (WIFSIGNALED(status)) {
        exit_code_ = 128 + WTERMSIG(status);
        append_line("[sig " + std::to_string(WTERMSIG(status)) + "]");
        ScreenManager::instance().toast("Terminated (sig " + std::to_string(WTERMSIG(status)) + ")");
    }
}

void RunnerScreen::on_tick() {
    poll_output();
}

void RunnerScreen::draw(Canvas& canvas) {
    has_drawn_once_ = true;
    auto now = std::chrono::steady_clock::now();
    auto total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time_).count();

    // While the program starts, at least 450 ms, and then when it has nothing to show
    const bool silent = !has_started_activity_;
    const bool starting = total_ms < 450 || (silent && !display_unused_ && total_ms < 20000 && !watch_.is_loaded(now));
    if (!exited_ && !is_graphics_ && (silent || starting)) {
        // Draw standard flat modal box consistent with ScreenManager modals
        const int bw = 138, bh = 50;
        const int bx = (LCD_WIDTH - bw) / 2;
        const int by = (LCD_HEIGHT - bh) / 2;

        canvas.frame(bx, by, bw, bh);

        // Circular rotating spinner animation (8 points around radius 6)
        int cx = bx + 22;
        int cy = by + 25;
        static const int offsets[8][2] = {
            { 0, -6}, { 4, -4}, { 6,  0}, { 4,  4},
            { 0,  6}, {-4,  4}, {-6,  0}, {-4, -4}
        };
        int step = (total_ms / 80) % 8;
        // Draw 8 dots, with 1 lead dot (3x3), 2 trail dots (2x2), and 5 faint tail dots (1x1)
        for (int i = 0; starting && i < 8; ++i) {
            int dot_idx = (step + i) % 8;
            int dx = cx + offsets[dot_idx][0];
            int dy = cy + offsets[dot_idx][1];
            if (i == 7) {
                canvas.rect(dx - 1, dy - 1, 3, 3, true); // leading dot
            } else if (i >= 5) {
                canvas.rect(dx, dy, 2, 2, true);         // trailing dots
            } else {
                canvas.px(dx, dy, true);                 // faint tail
            }
        }

        if (!starting) canvas.icon7("exec", cx - 3, cy - 3, true);
        const int seconds = static_cast<int>(total_ms / 1000);
        char running[24];
        std::snprintf(running, sizeof(running), "Running  %d:%02d", seconds / 60 % 1000, seconds % 60);
        canvas.text(starting ? "Starting..." : running, bx + 38, by + 9, true);
        canvas.text(program_name_, bx + 38, by + 21, true, bw - 44);
        canvas.text("Hold Back: stop", bx + 38, by + 33, true, bw - 44);
        return;
    }

    // Console area below status bar (y=0..10 is status bar + divider)
    canvas.rect(0, 11, LCD_WIDTH, LCD_HEIGHT - 11, false);

    const int kMaxRows = exited_ ? 10 : 11; // reserve bottom 12px for exit banner when finished
    const int total = static_cast<int>(log_lines_.size());
    int max_scroll = std::max(0, total - kMaxRows);
    int effective_scroll = std::clamp(scroll_offset_, 0, max_scroll);
    int first = max_scroll - effective_scroll;
    if (first < 0) first = 0;
    const int shown_count = std::min(kMaxRows, total - first);

    for (int i = 0; i < shown_count; ++i) {
        canvas.text(log_lines_[first + i], 2, 13 + i * 10, true, LCD_WIDTH - 4);
    }

    // Subtle scroll indicators if lines overflow
    if (first > 0) {
        canvas.text("^", LCD_WIDTH - 8, 13, true);
    }
    if (first + shown_count < total) {
        canvas.text("v", LCD_WIDTH - 8, exited_ ? (LCD_HEIGHT - 22) : (LCD_HEIGHT - 10), true);
    }

    // Blinking cursor on the last line when at bottom (400ms toggle)
    if (!exited_ && effective_scroll == 0 && (total_ms / 400) % 2 == 0) {
        std::string last_txt = (total > 0) ? log_lines_.back() : std::string{};
        int cursor_x = std::min(LCD_WIDTH - 6, 2 + canvas.measure_text(last_txt) + (last_txt.empty() ? 0 : 1));
        int cursor_row = std::max(0, std::min(kMaxRows - 1, shown_count - 1));
        canvas.rect(cursor_x, 13 + cursor_row * 10, 3, 7, true);
    }

    // Clear, unmistakable exit banner at bottom when program has finished
    if (exited_) {
        canvas.rect(0, LCD_HEIGHT - 12, LCD_WIDTH, 12, true);
        std::string status_lbl = (exit_code_ == 0)
            ? "DONE (0)"
            : ("EXIT " + std::to_string(exit_code_));
        canvas.text(status_lbl, 4, LCD_HEIGHT - 9, false);
        const char* hint = "[Back: close]";
        int hw = canvas.measure_text(hint);
        canvas.text(hint, LCD_WIDTH - hw - 4, LCD_HEIGHT - 9, false);
    }

    // If hold-to-kill is active, show only a thin discrete 3px progress bar at the very bottom
    if (escape_held_ && !exited_) {
        auto hold_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - escape_press_time_).count();
        int pct = std::clamp(static_cast<int>((hold_ms * 100) / kKillMs), 0, 100);
        int bar_w = (pct * LCD_WIDTH) / 100;
        canvas.rect(0, LCD_HEIGHT - 4, bar_w, 4, true);
    }
}

bool RunnerScreen::on_key(Key key) {
    if (key == Key::Up) {
        int max_scroll = std::max(0, static_cast<int>(log_lines_.size()) - 11);
        if (scroll_offset_ < max_scroll) {
            scroll_offset_++;
        }
        return true;
    }
    if (key == Key::Down) {
        if (scroll_offset_ > 0) {
            scroll_offset_--;
        }
        return true;
    }
    if (key == Key::Escape) {
        if (exited_) {
            ScreenManager::instance().pop_screen();
            return true;
        }

        // Program is still running: start the hold (handled in on_key_hold / on_key_release)
        if (!escape_held_) {
            escape_held_ = true;
            escape_sigint_sent_ = false;
            escape_press_time_ = std::chrono::steady_clock::now();
        }
        return true;
    }
    return false;
}

bool RunnerScreen::on_key_hold(Key key, int hold_ms) {
    if (key != Key::Escape || exited_ || !escape_held_) {
        return false;
    }
    if (hold_ms >= kInterruptMs && !escape_sigint_sent_ && pid_ > 0) {
        escape_sigint_sent_ = true;
        ::kill(-pid_, SIGINT);
    }
    if (hold_ms >= kKillMs) {
        escape_held_ = false;
        stop_process(true);
        ScreenManager::instance().consume_held_key();
        ScreenManager::instance().pop_screen();
        ScreenManager::instance().toast("Program stopped");
    }
    return true;
}

bool RunnerScreen::on_key_release(Key key) {
    if (key == Key::Escape && escape_held_) {
        escape_held_ = false;
        if (!escape_sigint_sent_) ScreenManager::instance().toast("Hold Back to stop");
        return true;
    }
    return false;
}

} // namespace ev3menu
