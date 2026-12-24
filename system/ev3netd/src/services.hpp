// The parts of ev3netd. All of them run in the one thread of the Loop.
#pragma once

#include "util.hpp"

#include <deque>
#include <optional>

struct DBusConnection;
struct DBusMessage;

namespace netd {

// /etc/ev3net.conf
struct Config {
    bool wifi = true;
    bool bt = true;
    bool bt_visible = true;
    bool ssh = true;
    std::string usb = "auto";    // auto, ncm, rndis, serial, off
    std::string usb_ok = "ncm";  // what the last computer understood in the mode auto
    std::string hostname = "ev3";
    std::string bt_name = "EV3";
    bool ip_static = false;      // Wi-Fi only
    std::string ip, mask = "255.255.255.0", gateway, dns;

    void load();
    void save() const;
};

// Answer to a client. It may be sent later, when the work is done.
class Reply {
public:
    using Send = std::function<void(const std::string&)>;
    explicit Reply(Send send) : send_(std::make_shared<Send>(std::move(send))) {}

    void ok(const std::string& body = {}) const { finish("ok\n" + body); }
    void error(const std::string& message) const { finish("error\t" + escape(message) + "\n"); }

private:
    void finish(const std::string& text) const {
        if (!*send_) return;
        const auto send = std::move(*send_);
        *send_ = nullptr;
        send(text);
    }
    std::shared_ptr<Send> send_;
};

// "key\tvalue\n" lines of the status
class Fields {
public:
    void add(const std::string& key, const std::string& value) { text_ += key + '\t' + escape(value) + '\n'; }
    void add(const std::string& key, const char* value) { add(key, std::string(value)); }
    void add(const std::string& key, bool value) { add(key, std::string(value ? "1" : "0")); }
    void add(const std::string& key, int value) { add(key, std::to_string(value)); }
    const std::string& text() const { return text_; }

private:
    std::string text_;
};

// DHCP client of one interface
class DhcpClient {
public:
    DhcpClient(Loop& loop, std::string interface, int metric)
        : loop_(loop), interface_(std::move(interface)), metric_(metric) {}
    ~DhcpClient() { stop(); }

    // With on_fail it gives up after three attempts, otherwise it never stops.
    void start(std::function<void()> on_fail = nullptr);
    void stop();
    bool running() const { return pid_ > 0; }

private:
    Loop& loop_;
    std::string interface_;
    int metric_;
    pid_t pid_{-1};
};

// Bridge br0 with the USB cable and all Bluetooth PAN clients. If the computer
// has a DHCP server (shared Internet) the brick is its client, else the brick is
// 10.0.1.1 and gives an address to the computer.
class Lan {
public:
    static constexpr const char* kBridge = "br0";
    static constexpr const char* kAddress = "10.0.1.1";

    explicit Lan(Loop& loop) : loop_(loop), dhcp_(loop, kBridge, 30) {}
    void start(const std::string& mac);
    void add_port(const std::string& interface);
    void links_changed();
    void status(Fields& out) const;

private:
    enum class Role { None, Asking, Client, Server };
    void serve();
    void look_for_server(Ms delay);
    void stop();

    Loop& loop_;
    DhcpClient dhcp_;
    pid_t server_{-1}, probe_{-1};
    Role role_{Role::None};
    bool interrupted_{false};
};

// USB device port: network or serial console
class Usb {
public:
    Usb(Loop& loop, Config& config, Lan& lan) : loop_(loop), config_(config), lan_(lan) {}
    void start(const std::string& serial);
    void set_mode(const std::string& mode, const Reply& reply);
    void links_changed();
    void status(Fields& out) const;

private:
    bool build(const std::string& profile);
    void remove();
    void poll_state();
    void run_console();
    bool linked() const;
    bool asleep() const;
    void greet();
    long received() const;

    Loop& loop_;
    Config& config_;
    Lan& lan_;
    std::string serial_, udc_, profile_, last_state_;
    int udc_fd_{-1}, attempts_{0}, greetings_{0};
    bool was_linked_{false};
    bool seen_{false};   // a computer is at the other end of the cable, not a charger
    Clock::time_point asleep_{}; // since when the cable has been quiet, or zero
    bool trying_{false}; // waiting for the computer to use the profile
    bool silent_{false}; // the computer did not use any
    pid_t console_{-1};
};

class Wifi {
public:
    Wifi(Loop& loop, Config& config) : loop_(loop), config_(config) {}
    void links_changed();
    void set_enabled(bool on);
    void apply_address();
    void scan(const Reply& reply);
    void connect(const std::string& ssid, const std::string& password, const Reply& reply, int patience = 30);
    void disconnect(const Reply& reply);
    void forget(const std::string& ssid, const Reply& reply);
    void status(Fields& out);

private:
    struct Saved { std::string id, ssid, flags; };
    struct Job { std::string ssid, id; bool created; Reply reply; bool associated{false}; };

    void start_supplicant();
    void stop_supplicant();
    void open_control();
    void on_event();
    std::string command(const std::string& text);
    std::vector<Saved> saved();
    std::string list();
    void connected();
    void disconnected();
    void finish_job(const std::string& error);
    void wait_address();

    Loop& loop_;
    Config& config_;
    std::string interface_;
    std::unique_ptr<DhcpClient> dhcp_;
    pid_t supplicant_{-1};
    int control_{-1}, events_{-1};
    bool connected_{false};
    std::optional<Job> job_;
    std::vector<Reply> scans_;
};

// Bluetooth through BlueZ: pairing, PAN in both directions and a serial port
class BluetoothTrace {
public:
    explicit BluetoothTrace(Loop& loop) : loop_(loop) {}
    void start();
    std::string text() const;

private:
    void receive();

    Loop& loop_;
    int fd_{-1};
    std::deque<std::string> lines_;
};

class Bluetooth {
public:
    Bluetooth(Loop& loop, Config& config, Lan& lan) : loop_(loop), config_(config), lan_(lan) {}
    void start();
    void set_enabled(bool on);
    void set_visible(bool on);
    bool set_name(const std::string& name);
    void scan(const Reply& reply, int seconds, int patience = 30);
    void list(const Reply& reply);
    void pair(const std::string& address, const Reply& reply, const std::string& pin = "");
    // service: "network", "serial" or empty for the first one that the device has
    void connect(const std::string& address, const std::string& service, const Reply& reply);
    void disconnect(const std::string& address, const Reply& reply);
    void forget(const std::string& address, const Reply& reply);
    void answer(bool yes, const Reply& reply);
    void links_changed();
    void status(Fields& out) const;
    std::string trace() const { return trace_.text(); }

    // called by the D-Bus callbacks
    void on_signal(DBusMessage* message);
    DBusMessage* on_call(DBusMessage* message);

private:
    struct Device {
        std::string address, name, icon;
        bool paired{false}, connected{false}, trusted{false}, nap{false}, serial{false}, named{false};
        int rssi{0};
    };
    struct Request { std::string device, code; DBusMessage* message; };
    using Done = std::function<void(DBusMessage* reply, const std::string& error)>;

    void start_daemons();
    void stop_daemons();
    void open_bus();
    void close_bus();
    void pump();
    void setup();
    void apply_settings();
    void call(DBusMessage* message, Done done);
    void set_property(const std::string& path, const char* interface, const char* name, int type,
                      const void* value);
    void update_device(const std::string& path, void* properties);
    void load_objects(DBusMessage* reply);
    std::string find(const std::string& address) const;
    std::string describe() const;
    void finish_request(bool accept);
    void stop_scan();
    void start_client(const std::string& interface);
    void register_profile(const char* path, const char* uuid, const char* name, uint16_t number);
    bool pass_to_link(int fd);
    void open_serial(int fd);
    void close_serial();

    Loop& loop_;
    Config& config_;
    Lan& lan_;
    DBusConnection* bus_{nullptr};
    int bus_fd_{-1};
    pid_t dbus_{-1}, bluez_{-1};
    bool ready_{false}, scanning_{false};
    std::optional<Reply> scan_reply_;
    std::string address_;
    std::map<std::string, Device> devices_; // by object path
    std::string pairing_;                   // path of the device that we pair ourselves
    std::string pin_;                         // for devices that ask for it, like the NXT
    std::optional<Request> request_;
    std::string client_interface_;
    std::unique_ptr<DhcpClient> dhcp_;
    BluetoothTrace trace_{loop_};
    int serial_{-1}, pty_{-1}, pty_slave_{-1};
    std::string serial_peer_;
};

// <hostname>.local and the search of the Java class BrickFinder
class Names {
public:
    Names(Loop& loop, Config& config) : loop_(loop), config_(config) {}
    void start();
    void addresses_changed();

private:
    void on_mdns();
    void on_discovery();
    void send(const iface::Address& address, uint16_t id, const void* to, size_t to_size);

    Loop& loop_;
    Config& config_;
    int mdns_{-1}, discovery_{-1};
    std::vector<std::string> joined_;
};

} // namespace netd
