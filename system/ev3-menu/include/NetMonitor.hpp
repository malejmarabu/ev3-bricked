#ifndef EV3_MENU_NET_MONITOR_HPP
#define EV3_MENU_NET_MONITOR_HPP

#include "ev3/net.hpp"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ev3menu {

// Keeps the state of the network up to date in the background, so that the UI
// never waits for it.
class NetMonitor {
public:
    static NetMonitor& instance();

    ev3::net::Status status() const;
    // Number that grows with every change of the status
    unsigned version() const { return version_.load(); }
    // Asks for the status now, e.g. after a change
    void refresh();
    // Less work while the screen is off or a program runs
    void set_relaxed(bool relaxed);

private:
    NetMonitor();
    void run();

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    ev3::net::Status status_;
    std::atomic<unsigned> version_{0};
    bool refresh_{false}, relaxed_{false};
    std::thread thread_;
};

// Requests of one screen. They run in the background; the results are handed over
// in the UI thread by deliver(), never after the screen is gone.
class NetRequests {
public:
    using Done = std::function<void(const ev3::net::Result&)>;

    NetRequests() = default;
    NetRequests(const NetRequests&) = delete;
    ~NetRequests() { mailbox_->closed = true; }

    void send(std::vector<std::string> words, Done done);
    // Returns true if something has finished.
    bool deliver();
    bool busy() const;

private:
    struct Mailbox {
        std::mutex mutex;
        int running{0};
        bool closed{false}; // only for the UI thread
        std::vector<std::pair<Done, ev3::net::Result>> finished;
    };
    std::shared_ptr<Mailbox> mailbox_{std::make_shared<Mailbox>()};
};

} // namespace ev3menu

#endif // EV3_MENU_NET_MONITOR_HPP
