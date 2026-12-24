// Wi-Fi through the control socket of wpa_supplicant.
#include "services.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <net/route.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace netd {

static constexpr const char* kConfigFile = "/etc/wpa_supplicant.conf";
static const std::string kControlDir = "/run/wpa_supplicant/";

// Keeps the current adapter, otherwise takes the first one.
static std::string find_interface(const std::string& current) {
    auto usable = [](const std::string& name) { return exists("/sys/class/net/" + name + "/phy80211"); };
    if (!current.empty() && usable(current)) return current;
    std::string best;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator("/sys/class/net", ec)) {
        const auto name = e.path().filename().string();
        if (name.starts_with("wlan") && usable(name) && (best.empty() || name < best)) best = name;
    }
    return best;
}

static std::string hex(const std::string& text) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (const unsigned char c : text) { out += digits[c >> 4]; out += digits[c & 15]; }
    return out;
}

// wpa_supplicant prints names with \xNN, \", \\ and friends
static std::string decode(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\' || i + 1 == text.size()) { out += text[i]; continue; }
        const char c = text[++i];
        if (c == 'x' && i + 2 < text.size()) {
            out += static_cast<char>(std::strtol(text.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else {
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'e' ? '\033' : c;
        }
    }
    return out;
}

static std::map<std::string, std::string> parse(const std::string& text) {
    std::map<std::string, std::string> out;
    for (const auto& line : split(text, '\n'))
        if (const auto eq = line.find('='); eq != std::string::npos) out[line.substr(0, eq)] = line.substr(eq + 1);
    return out;
}

static int connect_control(const std::string& path, const std::string& own) {
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    sockaddr_un local{}, remote{};
    local.sun_family = remote.sun_family = AF_UNIX;
    own.copy(local.sun_path, sizeof(local.sun_path) - 1);
    path.copy(remote.sun_path, sizeof(remote.sun_path) - 1);
    unlink(own.c_str());
    if (bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0 ||
        connect(fd, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

// ---------------------------------------------------------------- life cycle

void Wifi::links_changed() {
    const std::string found = find_interface(interface_);
    if (found != interface_) {
        stop_supplicant();
        interface_ = found;
        if (!interface_.empty()) {
            log("wifi: %s", interface_.c_str());
            dhcp_ = std::make_unique<DhcpClient>(loop_, interface_, 10);
            if (config_.wifi) start_supplicant();
        } else {
            dhcp_.reset();
        }
    }
}

void Wifi::set_enabled(bool on) {
    config_.wifi = on;
    config_.save();
    if (on) start_supplicant();
    else stop_supplicant();
}

void Wifi::start_supplicant() {
    if (interface_.empty() || supplicant_ > 0) return;
    if (!exists(kConfigFile))
        write_file_atomic(kConfigFile, "ctrl_interface=/run/wpa_supplicant\nupdate_config=1\n", 0600);
    iface::up(interface_);
    supplicant_ = loop_.spawn({"wpa_supplicant", "-i", interface_, "-D", "nl80211,wext", "-c", kConfigFile, "-q"},
                              [this](int status) {
        log("wpa_supplicant exited (%d)", status);
        supplicant_ = -1;
        stop_supplicant();
        if (config_.wifi) loop_.timer("wifi-start", Ms(5000), [this] { start_supplicant(); });
    });
    loop_.timer("wifi-open", Ms(200), [this] { open_control(); });
}

void Wifi::stop_supplicant() {
    for (const char* t : {"wifi-start", "wifi-open", "wifi-scan", "wifi-address"}) loop_.cancel(t);
    disconnected();
    finish_job("Wi-Fi is off");
    for (const auto& s : std::exchange(scans_, {})) s.error("Wi-Fi is off");
    for (int* fd : {&control_, &events_}) {
        if (*fd < 0) continue;
        loop_.unwatch(*fd);
        close(*fd);
        *fd = -1;
    }
    loop_.stop(supplicant_);
    if (!interface_.empty() && !config_.wifi) iface::up(interface_, false);
}

void Wifi::open_control() {
    const std::string path = kControlDir + interface_;
    control_ = connect_control(path, "/run/ev3/wpa-control");
    events_ = control_ < 0 ? -1 : connect_control(path, "/run/ev3/wpa-events");
    if (events_ < 0) {
        if (control_ >= 0) close(control_);
        control_ = -1;
        loop_.timer("wifi-open", Ms(300), [this] { open_control(); });
        return;
    }
    (void)!send(events_, "ATTACH", 6, 0);
    loop_.watch(events_, POLLIN, [this](short) { on_event(); });
    command("SCAN_INTERVAL 20");
    if (parse(command("STATUS"))["wpa_state"] == "COMPLETED") connected();
}

std::string Wifi::command(const std::string& text) {
    if (control_ < 0) return {};
    std::string buf(16384, '\0');
    while (recv(control_, buf.data(), buf.size(), MSG_DONTWAIT) > 0) {} // late answer to an old command
    if (send(control_, text.data(), text.size(), 0) < 0) return {};
    pollfd p{control_, POLLIN, 0};
    if (poll(&p, 1, 2000) <= 0) return {};
    const ssize_t n = recv(control_, buf.data(), buf.size(), 0);
    buf.resize(n > 0 ? static_cast<size_t>(n) : 0);
    return buf;
}

void Wifi::on_event() {
    char buf[1024];
    const ssize_t n = recv(events_, buf, sizeof(buf), MSG_DONTWAIT);
    if (n <= 0) return;
    const std::string event(buf, static_cast<size_t>(n));
    auto has = [&](const char* text) { return event.find(text) != std::string::npos; };

    if (has("CTRL-EVENT-CONNECTED")) {
        connected();
    } else if (has("CTRL-EVENT-DISCONNECTED")) {
        disconnected();
    } else if (has("CTRL-EVENT-SCAN-RESULTS")) {
        loop_.cancel("wifi-scan");
        const std::string networks = scans_.empty() ? "" : list();
        for (const auto& s : std::exchange(scans_, {})) s.ok(networks);
    } else if (has("CTRL-EVENT-SSID-TEMP-DISABLED") && has("reason=WRONG_KEY")) {
        if (job_ && !job_->associated) finish_job("wrong password");
    } else if (has("CTRL-EVENT-ASSOC-REJECT") && job_ && !job_->associated) {
        log("wifi: %s", event.c_str());
    }
}

// ---------------------------------------------------------------- connection

void Wifi::connected() {
    if (connected_) return;
    connected_ = true;
    log("wifi: connected");
    apply_address();
    if (job_) {
        job_->associated = true;
        command("ENABLE_NETWORK all"); // SELECT_NETWORK has disabled the others
        command("SAVE_CONFIG");
        loop_.timer("wifi-job", Ms(20000), [this] { finish_job("no IP address"); });
        wait_address();
    }
}

void Wifi::wait_address() {
    if (!job_) return;
    if (!iface::ipv4(interface_).empty()) return finish_job("");
    loop_.timer("wifi-address", Ms(200), [this] { wait_address(); });
}

void Wifi::disconnected() {
    if (!connected_) return;
    connected_ = false;
    log("wifi: disconnected");
    if (dhcp_) dhcp_->stop();
    iface::set_ipv4(interface_, "", "");
}

void Wifi::apply_address() {
    if (!connected_ || !dhcp_) return;
    if (!config_.ip_static) {
        if (!dhcp_->running()) {
            iface::set_ipv4(interface_, "", "");
            dhcp_->start();
        }
        return;
    }
    dhcp_->stop();
    // The script of the DHCP client also writes the routes and the name servers.
    const pid_t pid = loop_.spawn({"/usr/share/udhcpc/default.script", "bound"}, nullptr,
        {"interface=" + interface_, "ip=" + config_.ip, "subnet=" + config_.mask,
         "router=" + config_.gateway, "dns=" + config_.dns, "METRIC=10"});
    if (pid < 0) log("wifi: cannot set the address");
}

void Wifi::finish_job(const std::string& error) {
    loop_.cancel("wifi-job");
    loop_.cancel("wifi-address");
    if (!job_) return;
    const Job job = *std::exchange(job_, std::nullopt);
    if (error.empty()) return job.reply.ok();
    if (!job.associated) {
        // Back to the saved networks: without a new one that has never worked, and with
        // the old password of a known one.
        command("RECONFIGURE");
    }
    job.reply.error(error);
}

void Wifi::connect(const std::string& ssid, const std::string& password, const Reply& reply, int patience) {
    if (interface_.empty()) return reply.error("no Wi-Fi adapter");
    if (!config_.wifi) set_enabled(true);
    if (control_ < 0) {
        // just switched on
        if (patience == 0) return reply.error("Wi-Fi does not start");
        loop_.timer("wifi-retry", Ms(500), [=, this] {
            if (!config_.wifi) return reply.error("Wi-Fi is off");
            connect(ssid, password, reply, patience - 1);
        });
        return;
    }
    if (ssid.empty() || ssid.size() > 32) return reply.error("bad network name");
    if (!password.empty() && (password.size() < 8 || password.size() > 64))
        return reply.error("the password has 8 to 63 characters");
    finish_job("interrupted");

    std::string id;
    for (const auto& s : saved()) if (s.ssid == ssid) id = s.id;
    const bool created = id.empty();
    if (created) {
        id = trim(command("ADD_NETWORK"));
        if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
            return reply.error("wpa_supplicant refused the network");
        command("SET_NETWORK " + id + " ssid " + hex(ssid));
        command("SET_NETWORK " + id + " scan_ssid 1"); // hidden networks
    }
    if (!password.empty()) {
        const bool raw = password.size() == 64;
        bool wpa3 = false;
        for (const auto& line : split(command("SCAN_RESULTS"), '\n')) {
            const auto c = split(line, '\t');
            if (c.size() == 5 && decode(c[4]) == ssid)
                wpa3 = c[3].find("SAE") != std::string::npos && c[3].find("PSK") == std::string::npos;
        }
        command("SET_NETWORK " + id + " key_mgmt " + (wpa3 ? "SAE" : "WPA-PSK"));
        if (wpa3) command("SET_NETWORK " + id + " ieee80211w 2");
        if (trim(command("SET_NETWORK " + id + " psk " + (raw ? password : '"' + password + '"'))) != "OK") {
            if (created) command("REMOVE_NETWORK " + id);
            return reply.error("bad password");
        }
    } else if (created) {
        command("SET_NETWORK " + id + " key_mgmt NONE");
    }
    // The present connection says nothing about a new password.
    if (!password.empty()) command("DISCONNECT");
    disconnected();
    job_ = Job{ssid, id, created, reply};
    loop_.timer("wifi-job", Ms(25000), [this] { finish_job("the network did not answer"); });
    command("SELECT_NETWORK " + id);
    // There is no event when the brick is connected to this network already.
    auto now = parse(command("STATUS"));
    if (now["wpa_state"] == "COMPLETED" && decode(now["ssid"]) == ssid) connected();
}

void Wifi::disconnect(const Reply& reply) {
    command("DISCONNECT");
    reply.ok();
}

void Wifi::forget(const std::string& ssid, const Reply& reply) {
    for (const auto& s : saved()) {
        if (s.ssid != ssid) continue;
        command("REMOVE_NETWORK " + s.id);
        command("SAVE_CONFIG");
        return reply.ok();
    }
    reply.error("the network is not saved");
}

// ---------------------------------------------------------------- lists

std::vector<Wifi::Saved> Wifi::saved() {
    std::vector<Saved> out;
    for (const auto& line : split(command("LIST_NETWORKS"), '\n')) {
        const auto c = split(line, '\t');
        if (c.size() >= 4 && c[0] != "network id") out.push_back({c[0], decode(c[1]), c[3]});
    }
    return out;
}

void Wifi::scan(const Reply& reply) {
    if (interface_.empty()) return reply.error("no Wi-Fi adapter");
    if (!config_.wifi) return reply.error("Wi-Fi is off");
    scans_.push_back(reply);
    // also answers "FAIL-BUSY" of a running scan, which ends with the same event
    command("SCAN");
    loop_.timer("wifi-scan", Ms(8000), [this] {
        const std::string networks = list();
        for (const auto& s : std::exchange(scans_, {})) s.ok(networks);
    });
}

// ssid, dBm, secured, saved, connected
std::string Wifi::list() {
    const auto known = saved();
    const std::string current = connected_ ? decode(parse(command("STATUS"))["ssid"]) : "";
    std::map<std::string, std::pair<int, bool>> found;
    for (const auto& line : split(command("SCAN_RESULTS"), '\n')) {
        const auto c = split(line, '\t');
        if (c.size() != 5 || c[0] == "bssid / frequency / signal level / flags / ssid") continue;
        const std::string ssid = decode(c[4]);
        if (ssid.empty() || ssid[0] == '\0') continue;
        const int dbm = std::atoi(c[2].c_str());
        const bool secured = c[3].find("WPA") != std::string::npos || c[3].find("WEP") != std::string::npos ||
                             c[3].find("RSN") != std::string::npos;
        const auto it = found.find(ssid);
        if (it == found.end() || it->second.first < dbm) found[ssid] = {dbm, secured};
    }
    if (!current.empty() && !found.contains(current)) found[current] = {-60, true};

    std::vector<std::pair<std::string, std::pair<int, bool>>> order(found.begin(), found.end());
    std::sort(order.begin(), order.end(), [&](const auto& a, const auto& b) {
        if ((a.first == current) != (b.first == current)) return a.first == current;
        return a.second.first > b.second.first;
    });
    std::string out;
    for (const auto& [ssid, info] : order) {
        const bool is_saved = std::any_of(known.begin(), known.end(), [&](const Saved& s) { return s.ssid == ssid; });
        out += escape(ssid) + '\t' + std::to_string(info.first) + '\t' + (info.second ? '1' : '0') + '\t' +
               (is_saved ? '1' : '0') + '\t' + (ssid == current ? '1' : '0') + '\n';
    }
    return out;
}

void Wifi::status(Fields& out) {
    out.add("wifi.on", config_.wifi);
    std::string state = interface_.empty() ? "missing" : !config_.wifi ? "off"
                      : job_ ? "connecting" : connected_ ? "connected" : "idle";
    out.add("wifi.state", state);
    auto link = connected_ ? parse(command("STATUS")) : decltype(parse("")){};
    out.add("wifi.ssid", connected_ ? decode(link["ssid"]) : job_ ? job_->ssid : "");
    out.add("wifi.bssid", link["bssid"]);
    out.add("wifi.interface", interface_);
    out.add("wifi.signal", connected_ ? parse(command("SIGNAL_POLL"))["RSSI"] : "");
    out.add("wifi.ip", connected_ ? iface::ipv4(interface_) : "");
}

} // namespace netd
