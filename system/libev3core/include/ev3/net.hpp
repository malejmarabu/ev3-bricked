#ifndef EV3_NET_HPP
#define EV3_NET_HPP

#include "types.hpp"
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Wi-Fi, Bluetooth and USB of the brick. The work is done by the service ev3netd,
// these are its requests. All functions wait for the result; connecting may take
// up to a minute.
namespace ev3::net {

/// Answer of the network service. It can be used as a condition: if (!Wifi::connect(...)) ...
struct Result {
    bool ok{false};
    std::string error;                          ///< readable reason of a failure
    std::vector<std::vector<std::string>> rows; ///< data, the meaning depends on the request
    explicit operator bool() const noexcept { return ok; }
};

/// One request, e.g. call({"wifi", "connect", "Home", "password"}).
/// The command line tool "ev3net" sends the same words.
Result call(const std::vector<std::string>& words, Milliseconds timeout = Milliseconds(70000));

/// State of everything, e.g. get("wifi.state"), get("net.ip"), flag("bt.on")
class Status {
public:
    Status() = default;
    explicit Status(const Result& result);
    /// False when the network service does not run.
    bool valid() const noexcept { return !values_.empty(); }
    /// One value, empty when it is missing.
    const std::string& get(const std::string& key) const;
    /// Is the value "1"?
    bool flag(const std::string& key) const { return get(key) == "1"; }
    bool operator==(const Status&) const = default;
    /// All values.
    const std::map<std::string, std::string>& values() const noexcept { return values_; }

private:
    std::map<std::string, std::string> values_;
};
/// State of everything.
Status status();

/// Network that was found by Wifi::scan().
struct WifiNetwork {
    std::string name;
    int signal{0}; ///< dBm
    bool secured{false}, saved{false}, connected{false};
    /// Strength of the signal, 1 to 4.
    int bars() const noexcept { return signal >= -55 ? 4 : signal >= -67 ? 3 : signal >= -78 ? 2 : 1; }
};

// Used by the classes below
std::vector<WifiNetwork> wifi_networks(const Result& result);
std::vector<WifiNetwork> wifi_scan();
// An empty password uses the saved one.
Result wifi_connect(const std::string& ssid, const std::string& password = {});
Result wifi_disconnect();

/// Device that was found by Bluetooth::scan().
struct BluetoothDevice {
    std::string address, name;
    std::string kind; ///< like "computer" or "phone"
    bool paired{false}, connected{false};
    bool network{false}; ///< shares its network
    int signal{0}; ///< dBm, 0 = not known
};

// Used by the classes below
std::vector<BluetoothDevice> bluetooth_devices(const Result& result);
std::vector<BluetoothDevice> bluetooth_scan();
Result bluetooth_pair(const std::string& address);
// Joins the network of the device or opens its serial port.
Result bluetooth_connect(const std::string& address, const std::string& service = {});
Result bluetooth_disconnect(const std::string& address);

// Serial port of the connected Bluetooth device, opens like a file
inline constexpr const char* kBluetoothSerial = "/run/ev3/serial";

} // namespace ev3::net

namespace ev3 {

/// Text messages between bricks and computers, over a network or the serial port of
/// Bluetooth. One message is one line, so a computer needs only a common TCP socket.
///
/// Made by Network::connect(), Network::accept() and Bluetooth::open_serial().
class Connection {
public:
    Connection() = default;
    // Takes over an open descriptor.
    Connection(int fd, bool socket, std::string address);
    /// False when the connection could not be opened or has ended.
    bool is_open() const noexcept;
    explicit operator bool() const noexcept { return is_open(); }
    /// Sends a message of one line.
    bool send(std::string_view text);
    /// The next message. Nothing when the time is up (0 = no limit) or when the connection has ended.
    std::optional<std::string> receive(int32_t timeout_ms = 0);
    /// Waits for a message. False when the time is up (0 = no limit), true also when the connection has ended.
    bool wait(int32_t timeout_ms = 0);
    /// Ends the connection.
    void close();
    /// Address of the other side.
    std::string address() const;
    /// Why the connection could not be opened or was closed.
    std::string error() const;

private:
    friend class Network;
    friend class Bluetooth;
    static Connection failed(std::string error);
    struct State;
    std::shared_ptr<State> state_;
};

/// Network of the brick: Wi-Fi, USB and Bluetooth together.
class Network {
public:
    /// Port for connect() and accept().
    static constexpr int kPort = 5000;
    /// Everything about the network, e.g. status().get("net.ip")
    static net::Status status() { return net::status(); }
    /// IP address, empty without a network.
    static std::string address() { return status().get("net.ip"); }
    /// Has the brick an address?
    static bool is_connected() { return !address().empty(); }
    /// Other computers see the brick as <name>.local.
    static std::string name() { return status().get("host.name"); }
    /// Changes the name of the brick.
    static net::Result set_name(const std::string& name) { return net::call({"host", "name", name}); }
    /// The Wi-Fi gets its address from the router.
    static net::Result use_dhcp() { return net::call({"ip", "dhcp"}); }
    /// Permanent address of the Wi-Fi.
    static net::Result set_address(const std::string& address, const std::string& netmask,
                                   const std::string& gateway = {}, const std::string& dns = {}) {
        return net::call({"ip", "static", address, netmask, gateway, dns});
    }
    /// Connects to a program on a brick or a computer, the host is an address or a name like ev3.local.
    static Connection connect(const std::string& host, int port = kPort, int32_t timeout_ms = 10000);
    /// Waits until somebody connects. Without an error the connection is closed when the time is up (0 = no limit).
    static Connection accept(int port = kPort, int32_t timeout_ms = 0);
};

/// Wi-Fi of the brick, with an adapter in the USB port.
class Wifi {
public:
    /// Is an adapter connected?
    static bool is_available() { return net::status().get("wifi.state") != "missing"; }
    /// Is the Wi-Fi on?
    static bool is_enabled() { return net::status().flag("wifi.on"); }
    /// Turns the Wi-Fi on or off.
    static net::Result set_enabled(bool on) { return net::call({"wifi", "enable", on ? "1" : "0"}); }
    /// Is the brick in a network?
    static bool is_connected() { return net::status().get("wifi.state") == "connected"; }
    /// Name of the network, empty when there is none.
    static std::string network() { return net::status().get("wifi.ssid"); }
    /// IP address, empty when there is none.
    static std::string address() { return net::status().get("wifi.ip"); }
    /// Searches for networks.
    static std::vector<net::WifiNetwork> scan() { return net::wifi_scan(); }
    /// Without a password a saved or an open network is used.
    static net::Result connect(const std::string& name, const std::string& password = {}) { return net::wifi_connect(name, password); }
    /// Leaves the network.
    static net::Result disconnect() { return net::wifi_disconnect(); }
    /// Deletes a saved network.
    static net::Result forget(const std::string& name) { return net::call({"wifi", "forget", name}); }
};

/// Bluetooth of the brick.
class Bluetooth {
public:
    /// Somebody who wants to pair with the brick. The same code must be on both devices.
    struct Request { std::string name, code; };

    /// Does Bluetooth work?
    static bool is_available() { return net::status().get("bt.state") != "missing"; }
    /// Is Bluetooth on?
    static bool is_enabled() { return net::status().flag("bt.on"); }
    /// Turns Bluetooth on or off.
    static net::Result set_enabled(bool on) { return net::call({"bt", "enable", on ? "1" : "0"}); }
    /// Can other devices find the brick?
    static bool is_visible() { return net::status().flag("bt.visible"); }
    /// Shows the brick to other devices.
    static net::Result set_visible(bool on) { return net::call({"bt", "visible", on ? "1" : "0"}); }
    /// Is a device connected?
    static bool is_connected() { return net::status().get("bt.state") == "connected"; }
    /// Name that other devices see.
    static std::string name() { return net::status().get("bt.name"); }
    /// Changes the name.
    static net::Result set_name(const std::string& name) { return net::call({"bt", "name", name}); }
    /// Address of the brick, like 00:16:53:01:02:03.
    static std::string address() { return net::status().get("bt.address"); }
    /// Searches for devices.
    static std::vector<net::BluetoothDevice> scan(int seconds = 11) {
        return net::bluetooth_devices(net::call({"bt", "scan", std::to_string(seconds)}));
    }
    /// The known devices, without searching.
    static std::vector<net::BluetoothDevice> devices() { return net::bluetooth_devices(net::call({"bt", "list"})); }
    /// A PIN is needed only by old devices, like the NXT.
    static net::Result pair(const std::string& address, const std::string& pin = {}) { return net::call({"bt", "pair", address, pin}); }
    /// Somebody who wants to pair with the brick and the code to compare.
    static std::optional<Request> pairing_request();
    /// Answer to pairing_request().
    static net::Result answer(bool accept) { return net::call({"bt", "answer", accept ? "1" : "0"}); }
    /// The service is "network", "serial" or empty for the first one that the device has.
    static net::Result connect(const std::string& address, const std::string& service = {}) { return net::bluetooth_connect(address, service); }
    /// Ends the connection.
    static net::Result disconnect(const std::string& address) { return net::bluetooth_disconnect(address); }
    /// Removes the pairing.
    static net::Result forget(const std::string& address) { return net::call({"bt", "forget", address}); }
    /// Connection over the serial port of the connected device.
    static Connection open_serial();
};

/// USB connection with a computer.
class Usb {
public:
    /// auto, ncm, rndis, serial or off
    static std::string mode() { return net::status().get("usb.mode"); }
    /// Changes the mode.
    static net::Result set_mode(const std::string& mode) { return net::call({"usb", "mode", mode}); }
    /// Is a computer connected?
    static bool is_connected() { return net::status().get("usb.state") == "connected"; }
};

} // namespace ev3

#endif // EV3_NET_HPP
