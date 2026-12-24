#include "screens/NetworkScreen.hpp"
#include "ScreenManager.hpp"
#include "screens/EditorScreen.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace ev3menu {

using ev3::net::BluetoothDevice;
using ev3::net::Result;
using ev3::net::WifiNetwork;
using Clock = std::chrono::steady_clock;

namespace {

ScreenManager& manager() { return ScreenManager::instance(); }

template <typename Screen, typename... Args>
MenuItem open_item(std::string label, std::string icon, std::string value, Args... args) {
    return MenuItem::Action(std::move(label), [=] { manager().push_screen(std::make_unique<Screen>(args...)); },
                            std::move(icon), value.empty() ? ">" : std::move(value));
}

std::string bars(const WifiNetwork& n) {
    // filled and empty steps, the font has no block characters
    return std::string(static_cast<size_t>(n.bars()), '|') + std::string(static_cast<size_t>(4 - n.bars()), '.');
}

std::string wifi_text(const ev3::net::Status& s) {
    const auto& state = s.get("wifi.state");
    if (state == "connected") return s.get("wifi.ssid");
    if (state == "connecting") return "Connecting";
    if (state == "missing") return "No adapter";
    return state == "off" ? "Off" : "Not connected";
}

std::string bluetooth_text(const ev3::net::Status& s) {
    const auto& state = s.get("bt.state");
    if (state == "connected") return s.get("bt.device");
    if (state == "missing") return "No adapter";
    if (state == "starting") return "Starting";
    return state == "off" ? "Off" : s.flag("bt.visible") ? "Visible" : "On";
}

std::string usb_text(const ev3::net::Status& s) {
    const auto& state = s.get("usb.state");
    if (state == "connected") return "Connected";
    if (state == "connecting") return "Connecting";
    if (state == "silent") return "No answer";
    if (state == "off") return "Off";
    return state == "missing" ? "Not available" : "No cable";
}

std::string or_dashes(const std::string& text) { return text.empty() ? "--" : text; }

} // namespace

// ---------------------------------------------------------------- NetScreen

void NetScreen::rebuild() {
    net_ = NetMonitor::instance().status();
    seen_ = NetMonitor::instance().version();
    built_ = true;
    set_items(net_.valid() ? build() : std::vector<MenuItem>{MenuItem::Info("Starting the network...", "", "wifi")});
    changed_ = true;
}

NetScreen::~NetScreen() { manager().hide_activity(this); }

void NetScreen::request(std::vector<std::string> words, std::string activity, NetRequests::Done done) {
    // a search in the background may still run when this request ends
    const bool shown = !activity.empty();
    if (shown) manager().show_activity(this, std::move(activity));
    requests_.send(std::move(words), [this, shown, done = std::move(done)](const Result& result) {
        if (shown) manager().hide_activity(this);
        if (!result) manager().message(result.error);
        if (done) done(result);
    });
}

void NetScreen::background(std::vector<std::string> words, NetRequests::Done done) {
    requests_.send(std::move(words), std::move(done));
}

void NetScreen::on_tick() {
    changed_ = false;
    const bool finished = requests_.deliver();
    if (manager().current_screen() != this) return; // a result has opened or closed a screen
    update();
    if (finished || seen_ != NetMonitor::instance().version()) rebuild();
}

void NetScreen::draw(Canvas& canvas) {
    ListScreen::draw(canvas);
    if (searching_) canvas.icon7("scan", 165, 14, true);
}

// ---------------------------------------------------------------- Network

std::vector<MenuItem> NetworkScreen::build() {
    std::vector<MenuItem> list;
    list.push_back(open_item<WifiScreen>("Wi-Fi", "wifi", wifi_text(net_)));
    list.push_back(open_item<BluetoothScreen>("Bluetooth", "bt", bluetooth_text(net_)));
    list.push_back(open_item<UsbScreen>("USB", "usb", usb_text(net_)));
    list.push_back(open_item<RemoteScreen>("Remote Access", "lock", net_.flag("ssh.running") ? "On" : "Off"));
    list.push_back(open_item<IpScreen>("IP Address", "gear", net_.flag("ip.static") ? "Static" : "DHCP"));
    list.push_back(MenuItem::Action("Name", [this] {
        manager().push_screen(EditorScreen::create_text("Name", net_.get("host.name"), false, [this](const std::string& v) {
            if (v.empty()) return;
            request({"host", "name", v}, "", [this, v](const Result& r) { if (r) request({"bt", "name", v}, ""); });
        }));
    }, "edit", net_.get("host.name")));
    list.push_back(open_item<InterfacesScreen>("Interfaces", "link", ""));
    return list;
}

// ---------------------------------------------------------------- Wi-Fi

std::vector<MenuItem> WifiScreen::build() {
    std::vector<MenuItem> list;
    const auto& state = net_.get("wifi.state");
    if (state == "missing") {
        list.push_back(MenuItem::Info("No Wi-Fi adapter", "", "wifi"));
        list.push_back(MenuItem::Info("Plug one into the USB port", "", "usb"));
        list.push_back(MenuItem::Info("on the side of the brick", ""));
        return list;
    }
    on_ = net_.flag("wifi.on");
    auto toggle = MenuItem::Toggle("Wi-Fi", &on_, "wifi");
    toggle.on_action = [this] {
        networks_.clear();
        scanned_ = false;
        next_scan_ = {};
        request({"wifi", "enable", on_ ? "1" : "0"}, "");
    };
    list.push_back(std::move(toggle));
    if (!on_) return list;

    for (const auto& n : networks_) {
        const std::string value = n.connected ? "Connected" : (n.saved ? "Saved " : "") + bars(n);
        list.push_back(MenuItem::Action(n.name, [this, n] { choose(n); }, n.secured ? "lock" : "wifi", value));
    }
    if (networks_.empty()) list.push_back(MenuItem::Info(scanned_ ? "No networks found" : "Searching...", "", "scan"));
    list.push_back(MenuItem::Action("Hidden network", [this] {
        manager().push_screen(EditorScreen::create_text("Network name", "", false, [this](const std::string& ssid) {
            if (!ssid.empty()) ask_password(ssid, "");
        }));
    }, "edit", ">"));
    return list;
}

void WifiScreen::update() {
    if (net_.flag("wifi.on") && net_.get("wifi.state") != "missing" && !busy() && Clock::now() >= next_scan_) scan();
}

void WifiScreen::scan() {
    set_searching(true);
    background({"wifi", "scan"}, [this](const Result& r) {
        set_searching(false);
        scanned_ = true;
        next_scan_ = Clock::now() + std::chrono::seconds(15);
        if (r) networks_ = ev3::net::wifi_networks(r);
    });
}

void WifiScreen::choose(const WifiNetwork& n) {
    if (n.connected || n.saved) manager().push_screen(std::make_unique<WifiDetailScreen>(n));
    else if (n.secured) ask_password(n.name, "");
    else connect(n.name, "");
}

void WifiScreen::ask_password(const std::string& ssid, const std::string& initial) {
    manager().push_screen(EditorScreen::create_text("Password", initial, false,
                                                    [this, ssid](const std::string& password) { connect(ssid, password); }));
}

void WifiScreen::connect(const std::string& ssid, const std::string& password) {
    request({"wifi", "connect", ssid, password}, "Connecting to " + ssid, [this, ssid, password](const Result& r) {
        next_scan_ = {};
        if (r) {
            manager().toast("Connected", 2500);
            // until the next search
            for (auto& n : networks_) {
                n.connected = n.name == ssid;
                n.saved |= n.connected;
            }
        }
        // let the user correct a typo instead of writing everything again
        else if (r.error.find("password") != std::string::npos) ask_password(ssid, password);
    });
}

std::vector<MenuItem> WifiDetailScreen::build() {
    const std::string ssid = network_.name;
    const bool connected = net_.get("wifi.state") == "connected" && net_.get("wifi.ssid") == ssid;
    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("State", connected ? "Connected" : "Saved", "wifi"));
    list.push_back(MenuItem::Info("Signal", (connected ? or_dashes(net_.get("wifi.signal")) : std::to_string(network_.signal)) + " dBm", "scan"));
    if (connected) {
        list.push_back(MenuItem::Info("Address", or_dashes(net_.get("wifi.ip")), "info"));
        list.push_back(MenuItem::Action("Disconnect", [this] { request({"wifi", "disconnect"}, "Disconnecting"); }, "close"));
    } else {
        list.push_back(MenuItem::Action("Connect", [this, ssid] {
            request({"wifi", "connect", ssid, ""}, "Connecting");
        }, "link"));
        list.push_back(MenuItem::Action("New password", [this, ssid] {
            manager().push_screen(EditorScreen::create_text("Password", "", false, [this, ssid](const std::string& v) {
                request({"wifi", "connect", ssid, v}, "Connecting");
            }));
        }, "edit", ">"));
    }
    list.push_back(MenuItem::Action("Forget", [this, ssid] {
        manager().open_confirm("Forget " + ssid + "?", [this, ssid] {
            request({"wifi", "forget", ssid}, "", [](const Result& r) { if (r) manager().pop_screen(); });
        });
    }, "close"));
    return list;
}

// ---------------------------------------------------------------- Bluetooth

std::vector<MenuItem> BluetoothScreen::build() {
    std::vector<MenuItem> list;
    if (net_.get("bt.state") == "missing") {
        list.push_back(MenuItem::Info("Bluetooth is not available", "", "bt"));
        return list;
    }
    on_ = net_.flag("bt.on");
    visible_ = net_.flag("bt.visible");
    auto toggle = MenuItem::Toggle("Bluetooth", &on_, "bt");
    toggle.on_action = [this] { request({"bt", "enable", on_ ? "1" : "0"}, on_ ? "Starting" : ""); };
    list.push_back(std::move(toggle));
    if (!on_) return list;

    auto visible = MenuItem::Toggle("Visible to others", &visible_, "scan");
    visible.on_action = [this] { request({"bt", "visible", visible_ ? "1" : "0"}, ""); };
    list.push_back(std::move(visible));
    for (const auto& d : devices_)
        list.push_back(open_item<BluetoothDeviceScreen>(d.name, "bt", d.connected ? "Connected" : d.paired ? "Paired" : "", d));
    if (devices_.empty()) list.push_back(MenuItem::Info(searched_ ? "No devices found" : "Searching...", "", "scan"));
    list.push_back(MenuItem::Action("Name", [this] {
        manager().push_screen(EditorScreen::create_text("Bluetooth name", net_.get("bt.name"), false, [this](const std::string& v) {
            if (!v.empty()) request({"bt", "name", v}, "Saving", [](const Result& r) { if (r) manager().toast("Saved", 2500); });
        }));
    }, "edit", net_.get("bt.name")));
    list.push_back(MenuItem::Info("Address", or_dashes(net_.get("bt.address")), "info"));
    return list;
}

void BluetoothScreen::scan() {
    set_searching(true);
    // The first search finds everything, the next ones are short: a computer can hardly
    // connect to the brick while it searches.
    background({"bt", "scan", searched_ ? "5" : "11"}, [this](const Result& r) {
        set_searching(false);
        searched_ = true;
        next_scan_ = Clock::now() + std::chrono::seconds(15);
        if (r) devices_ = ev3::net::bluetooth_devices(r);
    });
}

void BluetoothScreen::update() {
    const auto& state = net_.get("bt.state");
    // a search would slow the connection down
    if (state == "on" && !searching() && net_.get("bt.request").empty() && Clock::now() >= next_scan_) scan();
    if ((state != "on" && state != "connected") || listing_ || Clock::now() < next_list_) return;
    // also shows devices while the search is still running
    listing_ = true;
    background({"bt", "list"}, [this](const Result& r) {
        listing_ = false;
        next_list_ = Clock::now() + std::chrono::seconds(2);
        if (r) devices_ = ev3::net::bluetooth_devices(r);
    });
}

std::vector<MenuItem> BluetoothDeviceScreen::build() {
    const std::string address = device_.address;
    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("State", device_.connected ? "Connected" : device_.paired ? "Paired" : "Not paired", "bt"));
    if (device_.connected) {
        if (!net_.get("bt.ip").empty()) list.push_back(MenuItem::Info("Address", net_.get("bt.ip"), "info"));
        if (net_.flag("bt.serial")) list.push_back(MenuItem::Info("Serial port", "Open", "link"));
        list.push_back(MenuItem::Action("Disconnect", [this, address] {
            request({"bt", "disconnect", address}, "Disconnecting");
        }, "close"));
    } else if (!device_.paired) {
        list.push_back(MenuItem::Action("Pair", [this, address] {
            request({"bt", "pair", address}, "Confirm the pairing on the other device", [](const Result& r) {
                if (r) manager().toast("Paired", 2500);
            });
        }, "link"));
    } else {
        auto connect = [this, address](const char* service) {
            request({"bt", "connect", address, service}, "Connecting", [](const Result& r) {
                if (r) manager().toast("Connected", 2500);
            });
        };
        // Windows offers no network, there the computer must connect to the brick.
        if (device_.network)
            list.push_back(MenuItem::Action("Join its network", [connect] { connect("network"); }, "link"));
        list.push_back(MenuItem::Action("Open serial port", [connect] { connect("serial"); }, "link"));
    }
    if (device_.paired)
        list.push_back(MenuItem::Action("Forget", [this, address] {
            manager().open_confirm("Forget this device?", [this, address] {
                request({"bt", "forget", address}, "", [](const Result& r) { if (r) manager().pop_screen(); });
            });
        }, "close"));
    list.push_back(MenuItem::Info("MAC", address, "info"));
    return list;
}

void BluetoothDeviceScreen::update() {
    if (listing_ || Clock::now() < next_list_) return;
    listing_ = true;
    background({"bt", "list"}, [this](const Result& r) {
        listing_ = false;
        next_list_ = Clock::now() + std::chrono::seconds(1);
        for (const auto& d : ev3::net::bluetooth_devices(r))
            if (d.address == device_.address) device_ = d;
    });
}

// ---------------------------------------------------------------- USB

std::vector<MenuItem> UsbScreen::build() {
    static const std::vector<std::pair<std::string, std::string>> modes = {
        {"Automatic", "auto"}, {"Network (NCM)", "ncm"}, {"Network (RNDIS)", "rndis"}, {"Serial console", "serial"}, {"Off", "off"}};
    std::vector<std::string> names;
    for (const auto& [name, id] : modes) {
        names.push_back(name);
        if (id == net_.get("usb.mode") && !busy()) mode_ = name;
    }
    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("Computer", usb_text(net_), "usb"));
    auto choice = MenuItem::Choice("Mode", &mode_, names, "gear");
    choice.on_action = [this] {
        for (const auto& [name, id] : modes)
            if (name == mode_) request({"usb", "mode", id}, "Changing");
    };
    list.push_back(std::move(choice));
    if (net_.get("usb.profile") == "serial") {
        list.push_back(MenuItem::Info("Open the COM port in a", "", "info"));
        list.push_back(MenuItem::Info("terminal, e.g. PuTTY", ""));
    } else if (net_.get("usb.state") == "silent") {
        list.push_back(MenuItem::Info("The computer sees the", "", "info"));
        list.push_back(MenuItem::Info("brick but does not connect.", ""));
        list.push_back(MenuItem::Info("Restart the computer or", ""));
        list.push_back(MenuItem::Info("try another mode.", ""));
    } else if (net_.get("usb.state") == "connected") {
        list.push_back(MenuItem::Info("Address", or_dashes(net_.get("lan.ip")), "info"));
        list.push_back(MenuItem::Info("Name", net_.get("host.name") + ".local", "info"));
        list.push_back(MenuItem::Info("Internet", net_.get("lan.role") == "client" ? "From computer" : "No", "link"));
    }
    return list;
}

// ---------------------------------------------------------------- remote access

std::vector<MenuItem> RemoteScreen::build() {
    std::vector<MenuItem> list;
    const bool has_password = net_.flag("ssh.password");
    auto set_password = [this] {
        manager().push_screen(EditorScreen::create_text("New password", "", false, [this](const std::string& v) {
            if (v.empty()) return;
            request({"ssh", "password", v}, "Saving", [](const Result& r) { if (r) manager().toast("Password saved", 2500); });
        }));
    };
    if (!has_password) {
        list.push_back(MenuItem::Info("SSH needs a password", "", "lock"));
        list.push_back(MenuItem::Action("Set password", set_password, "edit", ">"));
        return list;
    }
    on_ = net_.flag("ssh.on");
    auto toggle = MenuItem::Toggle("SSH and SFTP", &on_, "lock");
    toggle.on_action = [this] { request({"ssh", "enable", on_ ? "1" : "0"}, ""); };
    list.push_back(std::move(toggle));
    list.push_back(MenuItem::Action("Change password", set_password, "edit", ">"));
    if (on_) {
        list.push_back(MenuItem::Info("Connect with", "", "info"));
        list.push_back(MenuItem::Info("  ssh root@" + net_.get("host.name") + ".local", ""));
        if (!net_.get("net.ip").empty()) list.push_back(MenuItem::Info("  ssh root@" + net_.get("net.ip"), ""));
    }
    return list;
}

// ---------------------------------------------------------------- IP address

IpScreen::IpScreen() : NetScreen("IP Address") { rebuild(); }

std::vector<MenuItem> IpScreen::build() {
    if (!edited_) {
        mode_ = net_.flag("ip.static") ? "Static" : "DHCP";
        address_ = net_.get("ip.address");
        mask_ = net_.get("ip.netmask");
        gateway_ = net_.get("ip.gateway");
        dns_ = net_.get("ip.dns");
    }
    std::vector<MenuItem> list;
    list.push_back(MenuItem::Info("Now", or_dashes(net_.get("net.ip")), "info"));
    list.push_back(MenuItem::Info("Gateway", or_dashes(net_.get("net.gateway")), "info"));
    auto choice = MenuItem::Choice("Wi-Fi uses", &mode_, {"DHCP", "Static"}, "gear");
    choice.on_action = [this] {
        edited_ = true;
        if (mode_ == "DHCP") apply();
        else {
            // the present address is the best start
            if (address_.empty()) address_ = net_.get("wifi.ip");
            if (gateway_.empty()) gateway_ = net_.get("net.gateway");
            if (dns_.empty()) dns_ = gateway_;
            rebuild();
        }
    };
    list.push_back(std::move(choice));
    if (mode_ != "Static") return list;

    auto field = [&](const char* label, std::string IpScreen::*value) {
        list.push_back(MenuItem::Action(label, [this, label, value] {
            manager().push_screen(EditorScreen::create_ip(label, this->*value, [this, value](const std::string& v) {
                this->*value = v;
                edited_ = true;
                rebuild();
            }));
        }, "edit", or_dashes(this->*value)));
    };
    field("Address", &IpScreen::address_);
    field("Mask", &IpScreen::mask_);
    field("Gateway", &IpScreen::gateway_);
    field("DNS", &IpScreen::dns_);
    list.push_back(MenuItem::Action("Save", [this] { apply(); }, "disk"));
    return list;
}

void IpScreen::apply() {
    std::vector<std::string> words{"ip", "dhcp"};
    if (mode_ == "Static") words = {"ip", "static", address_, mask_, gateway_, dns_};
    request(std::move(words), "Saving", [this](const Result& r) {
        if (!r) return;
        edited_ = false;
        manager().toast("Saved");
    });
}

// ---------------------------------------------------------------- interfaces

std::vector<MenuItem> InterfacesScreen::build() {
    std::vector<MenuItem> list;
    std::error_code ec;
    std::vector<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator("/sys/class/net", ec)) names.push_back(e.path().filename());
    std::sort(names.begin(), names.end());
    auto read = [](const std::string& path) {
        std::string text;
        std::ifstream(path) >> text;
        return text;
    };
    auto size = [](const std::string& bytes) {
        const double b = std::strtod(bytes.c_str(), nullptr);
        char text[24];
        if (b >= 1048576) std::snprintf(text, sizeof(text), "%.1fM", b / 1048576);
        else std::snprintf(text, sizeof(text), "%.0fK", b / 1024);
        return std::string(text);
    };
    for (const auto& name : names) {
        if (name == "lo") continue;
        const std::string base = "/sys/class/net/" + name + "/";
        const bool up = read(base + "carrier") == "1";
        const std::string icon = name.starts_with("wlan") ? "wifi" : name.starts_with("usb") ? "usb"
                               : name.starts_with("bnep") ? "bt" : "link";
        list.push_back(MenuItem::Info(name, !up ? "Down" : size(read(base + "statistics/rx_bytes")) + " in " +
                                                size(read(base + "statistics/tx_bytes")) + " out", icon));
        if (up) list.push_back(MenuItem::Info("  " + read(base + "address"), ""));
    }
    return list;
}

void InterfacesScreen::update() {
    if (Clock::now() < next_) return;
    next_ = Clock::now() + std::chrono::seconds(1);
    rebuild();
}

} // namespace ev3menu
