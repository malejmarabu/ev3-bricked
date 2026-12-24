// How the menu finds out that a program without any output has started. Runs on a computer:
// g++ -std=c++20 -I../include watch.cpp -o watch && ./watch
#include "ProgramWatch.hpp"
#include <cstdio>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
static int fails;

static void work(std::chrono::milliseconds time) {
    volatile unsigned x = 0;
    for (const auto end = Clock::now() + time; Clock::now() < end;) x = x + 1;
}

// Seconds until the program is loaded, -1 when it is not in 4 s
template<class F> static double loaded(const char* what, double from, double to, F program, bool* display = nullptr, const std::string& screen = "/dev/fb0") {
    const pid_t p = fork();
    if (!p) {
        setpgid(0, 0);
        program();
        _exit(0);
    }
    setpgid(p, p);
    ev3menu::ProgramWatch watch(p, screen);
    const auto start = Clock::now();
    double result = -1;
    while (Clock::now() - start < 4s) {
        std::this_thread::sleep_for(50ms);
        if (watch.is_loaded(Clock::now())) {
            result = std::chrono::duration<double>(Clock::now() - start).count();
            break;
        }
    }
    if (display) *display = watch.has_display();
    kill(-p, SIGKILL);
    waitpid(p, nullptr, 0);
    const bool ok = from < 0 ? result < 0 : result >= from && result <= to;
    printf("%s  %s: %.1f s\n", ok ? "ok  " : "FAIL", what, result);
    fails += !ok;
    return result;
}

int main() {
    char name[] = "/tmp/screen.XXXXXX";
    const int fd = mkstemp(name);
    if (ftruncate(fd, 4096)) return 1;
    close(fd); // the programs would inherit it
    bool display = true;
    loaded("a program that waits", 0.3, 1.5, [] { pause(); }, &display, name);
    printf("%s  it has no display\n", display ? "FAIL" : "ok  ");
    fails += display;
    loaded("a slow start, then a loop with a sensor", 1.9, 3.6, [] { work(1800ms); for (;;) { work(1ms); usleep(10000); } });
    loaded("a script that starts another process", 1.9, 3.6, [] { if (!fork()) { work(1800ms); pause(); } pause(); });
    loaded("a program that only counts", -1, 0, [] { work(10s); });
    loaded("a program that draws", 0.3, 1.5, [&] {
        const int f = open(name, O_RDWR);
        if (mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0) == MAP_FAILED) _exit(1);
        close(f);
        pause();
    }, &display, name);
    printf("%s  its display is found after the file is closed\n", display ? "ok  " : "FAIL");
    fails += !display;
    unlink(name);
    printf("%d failures\n", fails);
    return fails != 0;
}
