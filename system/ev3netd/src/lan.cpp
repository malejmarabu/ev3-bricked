#include "services.hpp"

#include <sys/wait.h>

namespace netd {

// ---------------------------------------------------------------- DHCP client

void DhcpClient::start(std::function<void()> on_fail) {
    stop();
    // Without -R the client just ends when it is stopped. Otherwise its script could
    // remove an address that was set in the meantime.
    std::vector<std::string> args{"udhcpc", "-f", "-i", interface_, "-x", "hostname:" + read_line("/etc/hostname"),
                                  "-s", "/usr/share/udhcpc/default.script", "-T", on_fail ? "1" : "3", "-t", "3"};
    if (on_fail) args.push_back("-n");
    else { args.push_back("-A"); args.push_back("5"); }
    pid_ = loop_.spawn(args, [this, on_fail](int) {
        pid_ = -1;
        if (on_fail) on_fail();
        else loop_.timer("dhcp-" + interface_, Ms(5000), [this] { start(); });
    }, {"METRIC=" + std::to_string(metric_)});
}

void DhcpClient::stop() {
    loop_.cancel("dhcp-" + interface_);
    loop_.stop(pid_);
}

// ---------------------------------------------------------------- bridge

void Lan::start(const std::string& mac) {
    run({"modprobe", "bridge"});
    if (!iface::add_bridge(kBridge)) {
        log("cannot create %s", kBridge);
        return;
    }
    const std::string base = std::string("/sys/class/net/") + kBridge + "/bridge/";
    write_file(base + "stp_state", "0");
    write_file(base + "forward_delay", "0");
    // A fixed address: otherwise it would change with every cable.
    iface::set_mac(kBridge, mac);
    iface::up(kBridge);
}

void Lan::add_port(const std::string& interface) {
    iface::up(interface);
    if (!iface::bridge_add(kBridge, interface)) log("cannot add %s to %s", interface.c_str(), kBridge);
}

void Lan::links_changed() {
    bool linked = false;
    for (const auto& port : iface::bridge_ports(kBridge)) linked = linked || iface::carrier(port);

    // After an interruption there may be another computer, or the same one with other
    // settings, so a lease from before is not trusted.
    if (linked && (role_ == Role::None || (role_ == Role::Client && interrupted_))) {
        iface::set_ipv4(kBridge, "", "");
        role_ = Role::Asking;
        dhcp_.start([this] {
            // no lease, or the lease was lost because the computer stopped sharing
            serve();
        });
    } else if (!linked && role_ != Role::None) {
        // A short interruption, e.g. while the computer resets the port, is normal.
        interrupted_ = true;
        loop_.timer("lan-stop", Ms(1500), [this] { stop(); });
        return;
    }
    if (linked) {
        interrupted_ = false;
        loop_.cancel("lan-stop");
    }
    if (role_ == Role::Asking && !iface::ipv4(kBridge).empty()) role_ = Role::Client;
}

void Lan::serve() {
    log("lan: no DHCP server, the brick is %s", kAddress);
    role_ = Role::Server;
    iface::set_ipv4(kBridge, kAddress, "255.255.255.0");
    write_file("/run/ev3/udhcpd.leases", "");
    // No router and no DNS, so that the computer keeps using its own Internet.
    write_file("/run/ev3/udhcpd.conf",
               "interface br0\nstart 10.0.1.10\nend 10.0.1.50\nopt subnet 255.255.255.0\n"
               "opt lease 86400\nlease_file /run/ev3/udhcpd.leases\npidfile /run/ev3/udhcpd.pid\n");
    loop_.stop(server_);
    server_ = loop_.spawn({"udhcpd", "-f", "/run/ev3/udhcpd.conf"}, [this](int status) {
        log("udhcpd exited (%d)", status);
        server_ = -1;
        if (role_ == Role::Server) loop_.timer("lan-serve", Ms(2000), [this] { if (role_ == Role::Server) serve(); });
    });
    look_for_server(Ms(5000));
}

// Somebody may start to share the Internet while the cable is connected. Then the
// computer has another address and the brick must become its client.
void Lan::look_for_server(Ms delay) {
    loop_.timer("lan-look", delay, [this] {
        // Only asks, the script does nothing. Servers check for up to 3 seconds that an
        // address is free before they offer it.
        probe_ = loop_.spawn({"udhcpc", "-f", "-q", "-n", "-i", kBridge, "-s", "/bin/true", "-t", "3", "-T", "2"},
                             [this](int status) {
            probe_ = -1;
            if (role_ != Role::Server) return;
            if (status != 0) return look_for_server(Ms(20000));
            log("lan: the computer shares its network");
            stop();
        });
    });
}

void Lan::stop() {
    role_ = Role::None;
    loop_.cancel("lan-serve");
    loop_.cancel("lan-look");
    loop_.stop(probe_);
    dhcp_.stop();
    loop_.stop(server_);
    iface::set_ipv4(kBridge, "", "");
    links_changed(); // the cable may be back already
}

void Lan::status(Fields& out) const {
    static const char* const names[] = {"none", "asking", "client", "server"};
    out.add("lan.role", names[static_cast<int>(role_)]);
    out.add("lan.ip", iface::ipv4(kBridge));
}

} // namespace netd
