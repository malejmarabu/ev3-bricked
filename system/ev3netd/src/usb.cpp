// USB device port, built with configfs.
//
//   ncm     one function that Windows 11, Linux and macOS support
//   rndis   RNDIS for older Windows, ECM in the second configuration for the others
//   serial  a console without any network
//
// In the mode "auto" the brick tries NCM first. A computer without a driver leaves
// the network interface without a carrier and then the other profile is used.
#include "services.hpp"

#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

namespace netd {

namespace fs = std::filesystem;

static const std::string kConfigfs = "/sys/kernel/config";
static const std::string kGadget = kConfigfs + "/usb_gadget/ev3";

static void make_dir(const std::string& path) { mkdir(path.c_str(), 0755); }

static std::string mac(const std::string& serial, const char* prefix) {
    // the last three bytes of the Bluetooth address are unique for every brick
    std::string tail = serial.size() == 12 ? serial.substr(6) : "000001";
    return std::string(prefix) + ":" + tail.substr(0, 2) + ":" + tail.substr(2, 2) + ":" + tail.substr(4, 2);
}

void Usb::start(const std::string& serial) {
    serial_ = serial;
    run({"modprobe", "libcomposite"});
    // the kernel loads the modules of the functions by itself
    if (!exists(kConfigfs + "/usb_gadget")) mount("none", kConfigfs.c_str(), "configfs", 0, nullptr);

    std::error_code ec;
    for (const auto& e : fs::directory_iterator("/sys/class/udc", ec)) {
        udc_ = e.path().filename().string();
        break;
    }
    if (udc_.empty() || !exists(kConfigfs + "/usb_gadget")) {
        log("usb: no device controller");
        udc_.clear();
        return;
    }
    udc_fd_ = open(("/sys/class/udc/" + udc_ + "/state").c_str(), O_RDONLY | O_CLOEXEC);
    if (udc_fd_ >= 0) {
        loop_.watch(udc_fd_, POLLPRI, [this](short) { poll_state(); });
    }
    remove();
    if (config_.usb != "off") build(config_.usb == "auto" ? config_.usb_ok : config_.usb);
    poll_state();
}

bool Usb::build(const std::string& profile) {
    remove();
    profile_ = profile;
    make_dir(kGadget);
    if (!exists(kGadget)) return false;
    auto put = [](const std::string& name, const std::string& value) {
        if (!write_file(kGadget + "/" + name, value)) log("usb: cannot set %s", name.c_str());
    };
    put("idVendor", "0x0694");
    put("idProduct", "0x0005");
    // Windows remembers the driver for every revision, so each profile has its own.
    put("bcdDevice", profile == "ncm" ? "0x0801" : profile == "rndis" ? "0x0802" : "0x0803");
    put("bcdUSB", "0x0200");
    if (profile != "rndis") {
        put("bDeviceClass", "0xEF");
        put("bDeviceSubClass", "0x02");
        put("bDeviceProtocol", "0x01");
    }
    make_dir(kGadget + "/strings/0x409");
    put("strings/0x409/manufacturer", "LEGO Group");
    put("strings/0x409/product", "EV3 " + config_.hostname);
    put("strings/0x409/serialnumber", serial_.empty() ? "0" : serial_);

    auto configuration = [&](const std::string& id, const std::string& text, const std::string& function) {
        make_dir(kGadget + "/configs/" + id);
        put("configs/" + id + "/bmAttributes", "0xC0"); // self powered
        put("configs/" + id + "/MaxPower", "2");
        make_dir(kGadget + "/configs/" + id + "/strings/0x409");
        put("configs/" + id + "/strings/0x409/configuration", text);
        const std::string path = kGadget + "/functions/" + function;
        make_dir(path);
        return symlink(path.c_str(), (kGadget + "/configs/" + id + "/" + function).c_str()) == 0;
    };
    // The addresses must be set before a function is used in a configuration.
    auto network = [&](const std::string& function, const char* device, const char* host) {
        make_dir(kGadget + "/functions/" + function);
        put("functions/" + function + "/dev_addr", mac(serial_, device));
        put("functions/" + function + "/host_addr", mac(serial_, host));
    };
    auto windows = [&](const std::string& function, const std::string& interface, const char* id, const char* sub) {
        put("os_desc/use", "1");
        put("os_desc/b_vendor_code", "0xcd");
        put("os_desc/qw_sign", "MSFT100");
        const std::string base = "functions/" + function + "/os_desc/" + interface + "/";
        put(base + "compatible_id", id);
        if (*sub) put(base + "sub_compatible_id", sub);
        return symlink((kGadget + "/configs/c.1").c_str(), (kGadget + "/os_desc/c.1").c_str()) == 0;
    };

    bool ok;
    if (profile == "serial") {
        ok = configuration("c.1", "Serial console", "acm.usb0");
    } else if (profile == "rndis") {
        network("rndis.usb0", "02:16:53", "12:16:53");
        network("ecm.usb0", "06:16:53", "16:16:53");
        ok = configuration("c.1", "RNDIS", "rndis.usb0") && configuration("c.2", "CDC ECM", "ecm.usb0") &&
             windows("rndis.usb0", "interface.rndis", "RNDIS", "5162001");
    } else {
        network("ncm.usb0", "02:16:53", "12:16:53");
        ok = configuration("c.1", "CDC NCM", "ncm.usb0") &&
             windows("ncm.usb0", "interface.ncm", "WINNCM", "");
    }
    ok = write_file(kGadget + "/UDC", udc_) && ok;
    log("usb: %s %s", profile.c_str(), ok ? "ready" : "failed");
    if (!ok) return false;

    if (profile == "serial") {
        run_console();
    } else {
        std::error_code ec;
        for (const auto& f : fs::directory_iterator(kGadget + "/functions", ec)) {
            const std::string name = read_line(f.path().string() + "/ifname");
            if (iface::present(name)) lan_.add_port(name);
        }
    }
    return true;
}

void Usb::remove() {
    loop_.cancel("usb-try");
    trying_ = false;
    loop_.cancel("usb-greet");
    loop_.cancel("usb-greet-up");
    loop_.cancel("usb-console");
    was_linked_ = false;
    loop_.stop(console_);
    profile_.clear();
    if (!exists(kGadget)) return;
    write_file(kGadget + "/UDC", "\n");
    std::error_code ec;
    fs::remove(kGadget + "/os_desc/c.1", ec);
    for (const auto& c : fs::directory_iterator(kGadget + "/configs", ec)) {
        std::vector<fs::path> links;
        for (const auto& f : fs::directory_iterator(c.path(), ec))
            if (f.is_symlink(ec)) links.push_back(f.path());
        for (const auto& l : links) fs::remove(l, ec);
        rmdir((c.path() / "strings/0x409").c_str());
        rmdir(c.path().c_str());
    }
    for (const auto& f : fs::directory_iterator(kGadget + "/functions", ec)) rmdir(f.path().c_str());
    rmdir((kGadget + "/strings/0x409").c_str());
    if (rmdir(kGadget.c_str()) != 0) log("usb: old gadget is still there");
}

void Usb::poll_state() {
    if (udc_.empty()) return;
    const std::string state = read_line("/sys/class/udc/" + udc_ + "/state");
    if (state != last_state_) log("usb: %s", state.c_str());
    // Without a cable the controller of the brick does not say "not attached" but
    // "suspended", the same as with a sleeping computer.
    const bool was_asleep = asleep();
    if (state != "suspended") asleep_ = {};
    else if (state != last_state_) asleep_ = Clock::now();
    last_state_ = state;
    if (udc_fd_ >= 0) {
        // reading marks the change as seen
        char buf[32];
        (void)!pread(udc_fd_, buf, sizeof(buf), 0);
    }
    const bool host = state == "default" || state == "addressed" || state == "configured";
    if (host && was_asleep) {
        // the cable was connected again: the computer gets all attempts once more
        attempts_ = greetings_ = 0;
        silent_ = trying_ = false;
        loop_.cancel("usb-try");
    }
    if (host) seen_ = true;
    // Every attempt looks like a new device, so do not bother the computer forever.
    if (!host && state != "suspended") {
        loop_.timer("usb-gone", Ms(3000), [this] {
            attempts_ = greetings_ = 0;
            seen_ = silent_ = false;
        });
    } else {
        loop_.cancel("usb-gone");
    }
    if (linked()) silent_ = false;
    // A computer that has no driver for the brick suspends it after a while. The timer
    // must not start again with every change, otherwise it would never end.
    const bool waiting = seen_ && !linked() && config_.usb != "off" && (host || state == "suspended");
    if (!waiting) {
        loop_.cancel("usb-try");
        trying_ = false;
        return;
    }
    if (trying_ || silent_) return;
    trying_ = true;
    // Windows needs several seconds when it sees a brick for the first time.
    loop_.timer("usb-try", Ms(20000), [this] {
        trying_ = false;
        if (linked()) return;
        if (config_.usb != "auto" || attempts_ >= 2) {
            silent_ = true;
            log("usb: the computer does not finish the connection");
            return;
        }
        const std::string other = profile_ == "ncm" ? "rndis" : "ncm";
        log("usb: the computer does not use %s, trying %s", profile_.c_str(), other.c_str());
        ++attempts_;
        build(other);
        poll_state();
    });
}

bool Usb::asleep() const { return asleep_ != Clock::time_point{} && Clock::now() - asleep_ > Ms(3000); }

bool Usb::linked() const {
    std::error_code ec;
    if (profile_.empty()) return false;
    if (profile_ == "serial") return read_line("/sys/class/udc/" + udc_ + "/state") == "configured";
    for (const auto& f : fs::directory_iterator(kGadget + "/functions", ec))
        if (iface::carrier(read_line(f.path().string() + "/ifname"))) return true;
    return false;
}

// Packets that came from the computer
long Usb::received() const {
    long sum = 0;
    std::error_code ec;
    for (const auto& f : fs::directory_iterator(kGadget + "/functions", ec))
        sum += std::atol(read_line("/sys/class/net/" + read_line(f.path().string() + "/ifname") +
                                   "/statistics/rx_packets").c_str());
    return sum;
}

// Every computer sends something right after the cable is connected. Linux sometimes
// misses the message that the link is up and then stays silent; it needs to hear the
// message again.
void Usb::greet() {
    const bool now = profile_ != "serial" && linked();
    if (now == was_linked_) return;
    was_linked_ = now;
    if (!now) return loop_.cancel("usb-greet");
    loop_.timer("usb-greet", Ms(6000), [this, before = received()] {
        if (received() != before) {
            greetings_ = 0;
            return;
        }
        if (++greetings_ > 2) return;
        log("usb: the computer is silent, connecting again");
        std::error_code ec;
        for (const auto& f : fs::directory_iterator(kGadget + "/functions", ec)) {
            const std::string name = read_line(f.path().string() + "/ifname");
            if (!iface::carrier(name)) continue;
            iface::up(name, false);
            // not at once, the computer would miss the second message again
            loop_.timer("usb-greet-up", Ms(500), [name] { iface::up(name); });
        }
    });
}

void Usb::links_changed() {
    greet();
    if (config_.usb == "auto" && linked() && config_.usb_ok != profile_) {
        config_.usb_ok = profile_;
        config_.save();
    }
    poll_state();
}

void Usb::set_mode(const std::string& mode, const Reply& reply) {
    if (mode != "auto" && mode != "ncm" && mode != "rndis" && mode != "serial" && mode != "off")
        return reply.error("unknown USB mode");
    config_.usb = mode;
    config_.save();
    attempts_ = greetings_ = 0;
    seen_ = silent_ = false;
    if (udc_.empty()) return reply.error("no USB device port");
    remove();
    if (mode != "off" && !build(mode == "auto" ? config_.usb_ok : mode))
        return reply.error("USB could not be started");
    poll_state();
    reply.ok();
}

void Usb::run_console() {
    // Whoever holds the cable also holds the SD card, so there is no login.
    console_ = loop_.fork_child([] {
        setsid();
        int fd = -1;
        for (int i = 0; i < 50 && fd < 0; ++i) {
            fd = open("/dev/ttyGS0", O_RDWR); // waits for the computer
            if (fd < 0) usleep(100000);
        }
        if (fd < 0) _exit(1);
        ioctl(fd, TIOCSCTTY, 0);
        for (int i = 0; i < 3; ++i) dup2(fd, i);
        if (fd > 2) close(fd);
        setenv("TERM", "vt100", 1);
        if (chdir("/home/root") != 0) {}
        execl("/bin/sh", "-sh", nullptr);
    }, [this](int) {
        console_ = -1;
        loop_.timer("usb-console", Ms(1000), [this] { if (profile_ == "serial") run_console(); });
    });
}

void Usb::status(Fields& out) const {
    const std::string state = udc_.empty() ? "" : read_line("/sys/class/udc/" + udc_ + "/state");
    const bool active = state == "default" || state == "addressed" || state == "configured";
    const bool plugged = active || (state == "suspended" && seen_);
    out.add("usb.mode", config_.usb);
    out.add("usb.profile", profile_);
    out.add("usb.state", udc_.empty() ? "missing" : config_.usb == "off" ? "off"
                         : linked() && !asleep() ? "connected" : !plugged || (linked() && asleep()) ? "unplugged" : silent_ ? "silent" : "connecting");
}

} // namespace netd
