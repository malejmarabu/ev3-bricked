// ev3netd: USB, Wi-Fi, Bluetooth, names and remote access of the brick.
//
// Programs talk to it through the socket /run/ev3/net.sock (SOCK_SEQPACKET). One
// message is one request: words separated by tabs, with %XX for special characters.
// The answer is one message: "ok" and data lines, or "error <text>".
#include "services.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace netd {

static constexpr const char* kConfigFile = "/etc/ev3net.conf";
static constexpr const char* kSocket = "/run/ev3/net.sock";

void Config::load() {
    if (const std::string h = read_line("/etc/hostname"); !h.empty()) hostname = h;
    FILE* f = std::fopen(kConfigFile, "re");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        const std::string text = trim(line);
        const auto eq = text.find('=');
        if (text.empty() || text[0] == '#' || eq == std::string::npos) continue;
        const std::string key = trim(text.substr(0, eq)), v = trim(text.substr(eq + 1));
        const bool on = v == "1" || v == "on" || v == "yes" || v == "true";
        if (key == "wifi") wifi = on;
        else if (key == "bluetooth") bt = on;
        else if (key == "bluetooth_visible") bt_visible = on;
        else if (key == "bluetooth_name") bt_name = v;
        else if (key == "ssh") ssh = on;
        else if (key == "usb") usb = v;
        else if (key == "usb_last") usb_ok = v;
        else if (key == "ip_static") ip_static = on;
        else if (key == "ip") ip = v;
        else if (key == "netmask") mask = v;
        else if (key == "gateway") gateway = v;
        else if (key == "dns") dns = v;
    }
    std::fclose(f);
}

void Config::save() const {
    std::string t = "# Network settings, written by ev3netd\n";
    auto put = [&](const char* key, const std::string& v) { t += std::string(key) + "=" + v + "\n"; };
    auto flag = [&](const char* key, bool v) { put(key, v ? "1" : "0"); };
    flag("wifi", wifi);
    flag("bluetooth", bt);
    flag("bluetooth_visible", bt_visible);
    put("bluetooth_name", bt_name);
    flag("ssh", ssh);
    put("usb", usb);
    put("usb_last", usb_ok);
    flag("ip_static", ip_static);
    put("ip", ip);
    put("netmask", mask);
    put("gateway", gateway);
    put("dns", dns);
    if (!write_file_atomic(kConfigFile, t)) log("cannot write %s", kConfigFile);
}

static bool valid_ip(const std::string& text) {
    const auto parts = split(text, '.');
    return parts.size() == 4 && std::all_of(parts.begin(), parts.end(), [](const std::string& p) {
        return !p.empty() && p.size() <= 3 && p.find_first_not_of("0123456789") == std::string::npos &&
               std::stoi(p) <= 255;
    });
}

static bool has_password() {
    FILE* f = std::fopen("/etc/shadow", "re");
    char line[256];
    bool found = false;
    while (f && std::fgets(line, sizeof(line), f)) found = found || std::strncmp(line, "root:$", 6) == 0;
    if (f) std::fclose(f);
    return found;
}

class Daemon {
public:
    int run() {
        mkdir("/run/ev3", 0755);
        unlink("/run/ev3/serial");
        config_.load();
        sethostname(config_.hostname.c_str(), config_.hostname.size());
        iface::up("lo");
        listen();
        watch_kernel();

        const std::string serial = brick_serial();
        lan_.start(serial.size() == 12 ? "0a:16:53:" + serial.substr(6, 2) + ":" + serial.substr(8, 2) + ":" +
                                             serial.substr(10, 2) : "0a:16:53:00:00:01");
        usb_.start(serial);
        load_modules(); // USB devices that were connected before the start
        changed();
        bt_.start();
        names_.start();
        apply_ssh();
        loop_.run();
        return 0;
    }

private:
    // The Bluetooth address from the EEPROM, the only unique number of a brick.
    static std::string brick_serial() {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator("/sys/bus/nvmem/devices", ec)) {
            const int fd = open((e.path() / "nvmem").c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) continue;
            unsigned char mac[6] = {};
            const bool ok = pread(fd, mac, sizeof(mac), 0x3f06) == sizeof(mac);
            close(fd);
            // the same three bytes as in all addresses of LEGO
            if (!ok || mac[0] != 0x00 || mac[1] != 0x16 || mac[2] != 0x53) continue;
            char text[13];
            std::snprintf(text, sizeof(text), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            return text;
        }
        log("the EEPROM has no serial number");
        return {};
    }

    // ------------------------------------------------------------ kernel events

    void watch_kernel() {
        route_ = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
        sockaddr_nl a{};
        a.nl_family = AF_NETLINK;
        a.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR;
        if (bind(route_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) log("netlink: %s", std::strerror(errno));
        loop_.watch(route_, POLLIN, [this](short) {
            drain(route_);
            // several messages come together
            loop_.timer("changed", Ms(20), [this] { changed(); });
        });

        uevent_ = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
        a.nl_groups = 1;
        if (bind(uevent_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) log("uevent: %s", std::strerror(errno));
        loop_.watch(uevent_, POLLIN, [this](short) { on_uevent(); });
    }

    static void drain(int fd) {
        char buf[4096];
        while (recv(fd, buf, sizeof(buf), 0) > 0) {}
    }

    // There is no udev: load the driver of a device that was just connected.
    void on_uevent() {
        char buf[4096];
        ssize_t n;
        while ((n = recv(uevent_, buf, sizeof(buf) - 1, 0)) > 0) {
            buf[n] = '\0';
            const std::string_view event(buf, static_cast<size_t>(n));
            if (!event.starts_with("add@")) continue;
            const auto at = event.find(std::string_view("\0MODALIAS=", 10));
            if (at != std::string_view::npos) loop_.spawn({"modprobe", "-q", buf + at + 10});
        }
    }

    void load_modules() {
        loop_.spawn({"sh", "-c", "cat /sys/bus/usb/devices/*/modalias 2>/dev/null | while read -r m; do modprobe -q \"$m\"; done"});
    }

    void changed() {
        lan_.links_changed();
        usb_.links_changed();
        wifi_.links_changed();
        bt_.links_changed();
        names_.addresses_changed();
        sync_clock();
    }

    // The clock has no battery. Certificates need the right date.
    void sync_clock() {
        if (clock_set_ || iface::default_route().empty()) return;
        clock_set_ = true;
        loop_.spawn({"ntpd", "-n", "-q", "-p", "pool.ntp.org"}, [this](int status) {
            if (status == 0) loop_.spawn({"hwclock", "-w", "-u"});
            else loop_.timer("clock", Ms(60000), [this] { clock_set_ = false; sync_clock(); });
        });
    }

    // ------------------------------------------------------------ remote access

    void apply_ssh() {
        if (!password_checked_) {
            password_checked_ = true;
            netd::run({"ev3-remote-auth"}); // takes DEV_PASSWORD from EV3BOOT.INI
        }
        const bool wanted = config_.ssh && has_password();
        if (!wanted) return loop_.stop(ssh_);
        if (ssh_ > 0) return;
        mkdir("/etc/dropbear", 0700);
        ssh_ = loop_.spawn({"dropbear", "-F", "-R", "-K", "60"}, [this](int status) {
            log("dropbear exited (%d)", status);
            ssh_ = -1;
            loop_.timer("ssh", Ms(10000), [this] { apply_ssh(); });
        });
    }

    void set_password(const std::string& password, const Reply& reply) {
        if (password.size() < 4) return reply.error("the password needs 4 characters");
        if (password.find('\n') != std::string::npos) return reply.error("bad password");
        FILE* p = popen("chpasswd -c sha256 >/dev/null 2>&1", "we");
        if (!p) return reply.error("cannot set the password");
        std::fprintf(p, "root:%s\n", password.c_str());
        pclose(p); // the result is unknown, SIGCHLD may have taken it
        if (!has_password()) return reply.error("cannot set the password");
        sync();
        apply_ssh();
        reply.ok();
    }

    // ------------------------------------------------------------ requests

    void listen() {
        unlink(kSocket);
        server_ = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::strcpy(a.sun_path, kSocket);
        if (bind(server_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0 || ::listen(server_, 8) < 0) {
            log("%s: %s", kSocket, std::strerror(errno));
            return;
        }
        chmod(kSocket, 0600);
        loop_.watch(server_, POLLIN, [this](short) {
            const int fd = accept4(server_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd < 0) return;
            const long id = ++client_ids_;
            clients_[id] = fd;
            loop_.watch(fd, POLLIN, [this, fd, id](short) { on_client(fd, id); });
        });
    }

    void on_client(int fd, long id) {
        char buf[2048];
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            if (n < 0 && errno == EAGAIN) return;
            loop_.unwatch(fd);
            close(fd);
            clients_.erase(id);
            return;
        }
        std::vector<std::string> words;
        for (const auto& w : split(std::string_view(buf, static_cast<size_t>(n)), '\t')) words.push_back(unescape(w));
        handle(words, Reply([this, id](const std::string& text) {
            // the client may be gone before the work is done
            if (const auto c = clients_.find(id); c != clients_.end())
                (void)!send(c->second, text.data(), text.size(), MSG_NOSIGNAL);
        }));
    }

    void handle(const std::vector<std::string>& w, const Reply& reply) {
        auto arg = [&](size_t i) { return i < w.size() ? w[i] : std::string(); };
        const std::string area = arg(0), command = arg(1);
        const bool on = arg(2) == "1" || arg(2) == "on";

        if (area == "status") return status(reply);
        if (area == "wifi") {
            if (command == "enable") { wifi_.set_enabled(on); return reply.ok(); }
            if (command == "scan") return wifi_.scan(reply);
            if (command == "connect") return wifi_.connect(arg(2), arg(3), reply);
            if (command == "disconnect") return wifi_.disconnect(reply);
            if (command == "forget") return wifi_.forget(arg(2), reply);
        } else if (area == "bt") {
            if (command == "enable") { bt_.set_enabled(on); return reply.ok(); }
            if (command == "visible") { bt_.set_visible(on); return reply.ok(); }
            if (command == "name") {
                return bt_.set_name(arg(2)) ? reply.ok() : reply.error("bad name");
            }
            if (command == "scan") return bt_.scan(reply, arg(2).empty() ? 11 : std::clamp(std::atoi(arg(2).c_str()), 2, 30));
            if (command == "list") return bt_.list(reply);
            if (command == "trace") return reply.ok(bt_.trace());
            if (command == "pair") return bt_.pair(arg(2), reply, arg(3));
            if (command == "connect") return bt_.connect(arg(2), arg(3), reply);
            if (command == "disconnect") return bt_.disconnect(arg(2), reply);
            if (command == "forget") return bt_.forget(arg(2), reply);
            if (command == "answer") return bt_.answer(on, reply);
        } else if (area == "usb" && command == "mode") {
            return usb_.set_mode(arg(2), reply);
        } else if (area == "ip") {
            if (command == "dhcp") {
                config_.ip_static = false;
            } else if (command == "static") {
                for (size_t i = 2; i < 6; ++i)
                    if (!(i >= 4 && arg(i).empty()) && !valid_ip(arg(i))) return reply.error("bad address " + arg(i));
                config_.ip_static = true;
                config_.ip = arg(2);
                config_.mask = arg(3);
                config_.gateway = arg(4);
                config_.dns = arg(5);
            } else {
                return reply.error("unknown command");
            }
            config_.save();
            wifi_.apply_address();
            return reply.ok();
        } else if (area == "host" && command == "name") {
            const std::string name = arg(2);
            if (name.empty() || name.size() > 32 || name.front() == '-' || name.back() == '-' ||
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") !=
                    std::string::npos)
                return reply.error("use only letters, digits and -");
            config_.hostname = name;
            write_file_atomic("/etc/hostname", name + "\n");
            sethostname(name.c_str(), name.size());
            return reply.ok();
        } else if (area == "ssh") {
            if (command == "enable") {
                config_.ssh = on;
                config_.save();
                apply_ssh();
                return on && !has_password() ? reply.error("set a password first") : reply.ok();
            }
            if (command == "password") return set_password(arg(2), reply);
        }
        reply.error("unknown command");
    }

    void status(const Reply& reply) {
        Fields f;
        wifi_.status(f);
        bt_.status(f);
        usb_.status(f);
        lan_.status(f);
        std::string interface;
        const std::string gateway = iface::default_route(&interface);
        std::string ip = interface.empty() ? "" : iface::ipv4(interface);
        if (ip.empty())
            for (const auto& a : iface::addresses()) { ip = a.ip; break; }
        f.add("net.ip", ip);
        f.add("net.gateway", gateway);
        f.add("net.interface", interface);
        f.add("ip.static", config_.ip_static);
        f.add("ip.address", config_.ip);
        f.add("ip.netmask", config_.mask);
        f.add("ip.gateway", config_.gateway);
        f.add("ip.dns", config_.dns);
        f.add("host.name", config_.hostname);
        f.add("ssh.on", config_.ssh);
        f.add("ssh.password", has_password());
        f.add("ssh.running", ssh_ > 0);
        reply.ok(f.text());
    }

    Loop loop_;
    Config config_;
    Lan lan_{loop_};
    Usb usb_{loop_, config_, lan_};
    Wifi wifi_{loop_, config_};
    Bluetooth bt_{loop_, config_, lan_};
    Names names_{loop_, config_};
    int route_{-1}, uevent_{-1}, server_{-1};
    pid_t ssh_{-1};
    bool clock_set_{false}, password_checked_{false};
    long client_ids_{0};
    std::map<long, int> clients_;
};

} // namespace netd

static constexpr const char* kHelp =
    "ev3net                               state of everything\n"
    "ev3net wifi enable on|off\n"
    "ev3net wifi scan                     name, dBm, secured, saved, connected\n"
    "ev3net wifi connect <name> [password]\n"
    "ev3net wifi disconnect\n"
    "ev3net wifi forget <name>\n"
    "ev3net ip dhcp                       address of the Wi-Fi\n"
    "ev3net ip static <address> <netmask> [gateway] [dns]\n"
    "ev3net bt enable|visible on|off\n"
    "ev3net bt name <name>\n"
    "ev3net bt list                       address, name, paired, connected, signal, kind, network\n"
    "ev3net bt scan [seconds]\n"
    "ev3net bt pair <address> [pin]\n"
    "ev3net bt connect <address> [network|serial]\n"
    "ev3net bt disconnect|forget <address>\n"
    "ev3net bt answer on|off              confirms the code of a pairing\n"
    "ev3net usb mode auto|ncm|rndis|serial|off\n"
    "ev3net host name <name>              the brick is then <name>.local\n"
    "ev3net ssh enable on|off\n"
    "ev3net ssh password <password>\n"
    "ev3net report                        writes EV3REPORT.TXT to the SD card for a computer\n";

// Output of a command, at most for some seconds: a command that hangs must not stop the report.
static std::string output_of(const char* command) {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) < 0) return {};
    const pid_t child = fork();
    if (child == 0) {
        setsid(); // its own group, so that all its children can be stopped
        const int null = open("/dev/null", O_RDONLY);
        dup2(null, 0);
        dup2(ends[1], 1);
        dup2(ends[1], 2);
        execl("/bin/sh", "sh", "-c", command, nullptr);
        _exit(127);
    }
    close(ends[1]);
    std::string out;
    const auto end = netd::Clock::now() + netd::Ms(5000);
    for (;;) {
        const auto left = std::chrono::duration_cast<netd::Ms>(end - netd::Clock::now()).count();
        pollfd p{ends[0], POLLIN, 0};
        if (left <= 0 || poll(&p, 1, static_cast<int>(left)) <= 0) {
            out += "\n(stopped, it took too long)\n";
            break;
        }
        char buf[4096];
        const ssize_t n = read(ends[0], buf, sizeof(buf));
        if (n <= 0) break;
        out.append(buf, static_cast<size_t>(n));
    }
    close(ends[0]);
    if (child > 0) {
        kill(-child, SIGKILL);
        waitpid(child, nullptr, 0);
    }
    return out;
}

// Everything that helps to find out why a connection does not work. The file gets its
// name when it is complete.
static int report() {
    static const std::string kFile = "/media/bootfs/EV3REPORT.TXT", kPart = "/media/bootfs/EV3REPORT.TMP";
    const int fd = open(kPart.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        std::fprintf(stderr, "the SD card cannot be written\n");
        return 1;
    }
    bool ok = true;
    for (const char* command : {"cat /proc/version /proc/uptime /run/boot_times", "ev3net status", "cat /run/ev3/netd.log", "cat /run/ev3/link.log", "ev3net bt trace",
                                "ev3net bt list", "dbus-send --system --print-reply --dest=org.bluez /org/bluez/hci0 "
                                "org.freedesktop.DBus.Properties.GetAll string:org.bluez.Adapter1", "grep -H . /sys/class/udc/*/state",
                                "ifconfig -a", "lsmod", "ps", "free", "dmesg"}) {
        const std::string text = std::string("\n===== ") + command + "\n" + output_of(command);
        for (size_t done = 0; ok && done < text.size();) {
            const ssize_t n = write(fd, text.data() + done, text.size() - done);
            ok = n > 0;
            done += ok ? static_cast<size_t>(n) : 0;
        }
    }
    ok = fsync(fd) == 0 && ok;
    close(fd);
    ok = ok && rename(kPart.c_str(), kFile.c_str()) == 0;
    sync();
    if (ok) std::puts("EV3REPORT.TXT is on the SD card");
    else std::fprintf(stderr, "the SD card is full\n");
    return ok ? 0 : 1;
}

// "ev3net <words>" sends one request and prints the answer.
static int client(int argc, char** argv) {
    if (const std::string_view first = argc > 1 ? argv[1] : ""; first == "help" || first == "--help" || first == "-h") {
        std::fputs(kHelp, stdout);
        return 0;
    } else if (first == "report") {
        return report();
    }
    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::strcpy(a.sun_path, netd::kSocket);
    if (connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) {
        std::fprintf(stderr, "the network service is not running\n");
        return 2;
    }
    std::string request;
    for (int i = 1; i < argc; ++i) request += (i > 1 ? "\t" : "") + netd::escape(argv[i]);
    if (request.empty()) request = "status";
    std::string answer(65536, '\0');
    (void)!send(fd, request.data(), request.size(), MSG_NOSIGNAL);
    const ssize_t n = recv(fd, answer.data(), answer.size(), 0);
    if (n <= 0) return 2;
    answer.resize(static_cast<size_t>(n));
    if (answer.starts_with("ok\n")) {
        std::fputs(answer.c_str() + 3, stdout);
        return 0;
    }
    std::fprintf(stderr, "%s", netd::unescape(answer.substr(answer.find('\t') + 1)).c_str());
    return 1;
}

int main(int argc, char** argv) {
    const std::string_view name = argv[0];
    if (argc > 1 || name.ends_with("ev3net")) return client(argc, argv);
    return netd::Daemon().run();
}
