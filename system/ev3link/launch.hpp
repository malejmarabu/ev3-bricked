// How a program of the user is started. The menu and ev3link use the same rules.
#pragma once

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <pty.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace launch {

// Another place only for tests on a computer
inline std::string place(const char* name, const char* usual) {
    const char* value = std::getenv(name);
    return value ? value : usual;
}

inline std::vector<std::string> command(const std::string& path) {
    const auto ends = [&](const char* s) { return path.ends_with(s); };
    if (ends(".py")) {
        // CPython unless the first line asks for MicroPython
        std::string first;
        std::ifstream script(path);
        std::getline(script, first);
        if (first.starts_with("#!") && first.find("micropython") != std::string::npos) return {"micropython", path};
        return {"python3", "-u", path};
    }
    if (ends(".sh")) return {"sh", path};
    if (ends(".jar")) return {place("BRICKED_HOME", "/home/root/bricked") + "/bin/jrun", "-jar", path};
    return {path};
}

// The same with a debugger that waits on this port of the brick. Empty for a program that has none.
inline std::vector<std::string> debug(const std::string& path, const std::string& port) {
    auto args = command(path);
    if (args[0] == "python3") return {"python3", "-u", place("EV3LINK_DEBUGGER", "/usr/lib/ev3/debugger.py"), port, path};
    if (path.ends_with(".jar")) {
        args.insert(args.begin() + 1, "-agentlib:jdwp=transport=dt_socket,server=y,suspend=y,address=127.0.0.1:" + port);
        return args;
    }
    if (args.size() > 1) return {};
    return {"gdbserver", "--once", "--no-startup-with-shell", "127.0.0.1:" + port, path};
}

// A terminal that changes nothing in the text: fd[0] is ours, fd[1] is for the program. The program
// does not see its own input again and gets it by lines.
inline bool terminal(int fd[2]) {
    termios t{};
    t.c_cflag = CS8 | CREAD | CLOCAL;
    t.c_iflag = IUTF8;
    t.c_lflag = ICANON;
    for (size_t i = 0; i < NCCS; ++i) t.c_cc[i] = _POSIX_VDISABLE;
    t.c_cc[VEOF] = 4;
    cfsetspeed(&t, B38400);
    if (openpty(&fd[0], &fd[1], nullptr, &t, nullptr) != 0) return false;
    for (int i = 0; i < 2; ++i) fcntl(fd[i], F_SETFD, FD_CLOEXEC);
    return true;
}

// Only in a child process, never returns.
[[noreturn]] inline void exec(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
    dprintf(2, "cannot run %s: %s\n", argv[0], std::strerror(errno));
    _exit(127);
}

} // namespace launch
