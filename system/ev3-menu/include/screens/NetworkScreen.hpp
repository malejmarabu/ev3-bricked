#ifndef EV3_MENU_NETWORK_SCREEN_HPP
#define EV3_MENU_NETWORK_SCREEN_HPP

#include "ListScreen.hpp"
#include "NetMonitor.hpp"
#include <chrono>
#include <string>
#include <vector>

namespace ev3menu {

// Common part of the network screens: the list is built again whenever the state
// of the network changes or a request ends.
class NetScreen : public ListScreen {
public:
    explicit NetScreen(std::string title) : ListScreen(std::move(title)) {}
    ~NetScreen() override;

    void draw(Canvas& canvas) override;
    void on_tick() override;
    bool needs_periodic_redraw() const override { return changed_; }

protected:
    virtual std::vector<MenuItem> build() = 0;
    // Called with every tick
    virtual void update() {}

    void rebuild();
    // Shows the activity in a window until the request ends. On failure the error is shown,
    // done is called in both cases.
    void request(std::vector<std::string> words, std::string activity, NetRequests::Done done = nullptr);
    // For searches that nobody has asked for: their errors are not shown.
    void background(std::vector<std::string> words, NetRequests::Done done);
    bool busy() const { return requests_.busy(); }
    // A small icon in the corner while a search runs in the background
    void set_searching(bool on) { changed_ |= on != searching_; searching_ = on; }
    bool searching() const { return searching_; }

    ev3::net::Status net_;

private:
    NetRequests requests_;
    unsigned seen_{0};
    bool built_{false}, changed_{false}, searching_{false};
};

class NetworkScreen : public NetScreen {
public:
    NetworkScreen() : NetScreen("Network") { rebuild(); }

protected:
    std::vector<MenuItem> build() override;
};

class WifiScreen : public NetScreen {
public:
    WifiScreen() : NetScreen("Wi-Fi") { rebuild(); }

protected:
    std::vector<MenuItem> build() override;
    void update() override;

private:
    void scan();
    void choose(const ev3::net::WifiNetwork& network);
    void ask_password(const std::string& ssid, const std::string& initial);
    void connect(const std::string& ssid, const std::string& password);

    bool on_{false};
    std::vector<ev3::net::WifiNetwork> networks_;
    bool scanned_{false};
    std::chrono::steady_clock::time_point next_scan_{};
};

class WifiDetailScreen : public NetScreen {
public:
    explicit WifiDetailScreen(ev3::net::WifiNetwork network) : NetScreen(network.name), network_(std::move(network)) {
        rebuild();
    }

protected:
    std::vector<MenuItem> build() override;

private:
    ev3::net::WifiNetwork network_;
};

class BluetoothScreen : public NetScreen {
public:
    BluetoothScreen() : NetScreen("Bluetooth") { rebuild(); }

protected:
    std::vector<MenuItem> build() override;
    void update() override;

private:
    void scan();

    bool on_{false}, visible_{false};
    std::vector<ev3::net::BluetoothDevice> devices_;
    bool searched_{false}, listing_{false};
    std::chrono::steady_clock::time_point next_list_{}, next_scan_{};
};

class BluetoothDeviceScreen : public NetScreen {
public:
    explicit BluetoothDeviceScreen(ev3::net::BluetoothDevice device)
        : NetScreen(device.name), device_(std::move(device)) { rebuild(); }

protected:
    std::vector<MenuItem> build() override;
    void update() override;

private:
    ev3::net::BluetoothDevice device_;
    bool listing_{false};
    std::chrono::steady_clock::time_point next_list_{};
};

class UsbScreen : public NetScreen {
public:
    UsbScreen() : NetScreen("USB") { rebuild(); }

protected:
    std::vector<MenuItem> build() override;

private:
    std::string mode_;
};

// SSH, SFTP and the name of the brick
class RemoteScreen : public NetScreen {
public:
    RemoteScreen() : NetScreen("Remote Access") { rebuild(); }

protected:
    std::vector<MenuItem> build() override;

private:
    bool on_{false};
};

// Address of the Wi-Fi
class IpScreen : public NetScreen {
public:
    IpScreen();

protected:
    std::vector<MenuItem> build() override;

private:
    void apply();

    std::string mode_, address_, mask_, gateway_, dns_;
    bool edited_{false};
};

class InterfacesScreen : public NetScreen {
public:
    InterfacesScreen() : NetScreen("Interfaces") { rebuild(); }

protected:
    std::vector<MenuItem> build() override;
    void update() override;

private:
    std::chrono::steady_clock::time_point next_{};
};

} // namespace ev3menu

#endif // EV3_MENU_NETWORK_SCREEN_HPP
