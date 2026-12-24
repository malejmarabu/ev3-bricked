#include "NetMonitor.hpp"

namespace ev3menu {

NetMonitor& NetMonitor::instance() {
    // Never destroyed, its thread ends with the process.
    static NetMonitor& inst = *new NetMonitor;
    return inst;
}

NetMonitor::NetMonitor() : thread_(&NetMonitor::run, this) {}

ev3::net::Status NetMonitor::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

void NetMonitor::refresh() {
    std::lock_guard lock(mutex_);
    refresh_ = true;
    wake_.notify_all();
}

void NetMonitor::set_relaxed(bool relaxed) {
    std::lock_guard lock(mutex_);
    if (relaxed_ == relaxed) return;
    relaxed_ = relaxed;
    refresh_ = true;
    wake_.notify_all();
}

void NetMonitor::run() {
    for (;;) {
        auto now = ev3::net::status();
        std::unique_lock lock(mutex_);
        if (!(now == status_)) {
            status_ = std::move(now);
            ++version_;
        }
        wake_.wait_for(lock, std::chrono::milliseconds(relaxed_ ? 5000 : 1000), [this] { return refresh_; });
        refresh_ = false;
    }
}

void NetRequests::send(std::vector<std::string> words, Done done) {
    {
        std::lock_guard lock(mailbox_->mutex);
        ++mailbox_->running;
    }
    std::thread([box = mailbox_, words = std::move(words), done = std::move(done)]() mutable {
        auto result = ev3::net::call(words);
        NetMonitor::instance().refresh();
        std::lock_guard lock(box->mutex);
        --box->running;
        box->finished.emplace_back(std::move(done), std::move(result));
    }).detach();
}

bool NetRequests::deliver() {
    std::vector<std::pair<Done, ev3::net::Result>> finished;
    {
        std::lock_guard lock(mailbox_->mutex);
        finished.swap(mailbox_->finished);
    }
    const auto box = mailbox_; // a handler may close the screen
    for (auto& [done, result] : finished)
        if (done && !box->closed) done(result);
    return !finished.empty();
}

bool NetRequests::busy() const {
    std::lock_guard lock(mailbox_->mutex);
    return mailbox_->running > 0;
}

} // namespace ev3menu
