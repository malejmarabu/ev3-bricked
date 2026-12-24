// Messages over TCP and over the serial port of Bluetooth, one line for each.
#include "ev3/net.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <ifaddrs.h>
#include <mutex>
#include <net/if.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace ev3 {

namespace {

constexpr size_t kMaxLine = 16000;
using Clock = std::chrono::steady_clock;

// Time left for poll(); a timeout of 0 means no limit.
class Deadline {
public:
    explicit Deadline(int32_t ms) : limited_(ms > 0), end_(Clock::now() + Milliseconds(ms)) {}
    int left() const {
        if (!limited_) return -1;
        const auto ms = std::chrono::ceil<Milliseconds>(end_ - Clock::now()).count();
        return ms > 0 ? static_cast<int>(ms) : 0;
    }

private:
    bool limited_;
    Clock::time_point end_;
};

bool ready(int fd, short events, const Deadline& deadline) {
    pollfd p{fd, events, 0};
    int r;
    do r = ::poll(&p, 1, deadline.left());
    while (r < 0 && errno == EINTR);
    return r > 0;
}

std::string to_text(const sockaddr_in& a) {
    char text[INET_ADDRSTRLEN] = "";
    ::inet_ntop(AF_INET, &a.sin_addr, text, sizeof(text));
    return text;
}

// The system has no resolver for names like ev3.local: ask in all networks and take the
// first answer (RFC 6762, a one-shot query).
bool resolve_local(const std::string& host, in_addr& out) {
    std::string q("\0\0\0\0\0\1\0\0\0\0\0\0", 12);
    for (size_t at = 0; at < host.size();) {
        const size_t end = std::min(host.find('.', at), host.size());
        if (end == at || end - at > 63) return false;
        q += static_cast<char>(end - at);
        q.append(host, at, end - at);
        at = end + 1;
    }
    q.append("\0\0\1\0\1", 5); // the end of the name, type A, class IN

    const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(5353);
    ::inet_pton(AF_INET, "224.0.0.251", &group.sin_addr);
    bool found = false;
    for (int attempt = 0; attempt < 3 && !found; ++attempt) {
        ifaddrs* all = nullptr;
        if (::getifaddrs(&all) == 0) {
            for (const auto* i = all; i; i = i->ifa_next) {
                if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_MULTICAST)) continue;
                ip_mreqn from{};
                from.imr_address = reinterpret_cast<const sockaddr_in*>(i->ifa_addr)->sin_addr;
                ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &from, sizeof(from));
                ::sendto(fd, q.data(), q.size(), 0, reinterpret_cast<const sockaddr*>(&group), sizeof(group));
            }
            ::freeifaddrs(all);
        }
        const Deadline deadline(700);
        while (!found && ready(fd, POLLIN, deadline)) {
            uint8_t b[1500];
            const ssize_t n = ::recv(fd, b, sizeof(b), 0);
            if (n < 12 || !(b[2] & 0x80)) continue;
            auto word = [&](ssize_t at) { return b[at] << 8 | b[at + 1]; };
            // a name ends with a zero or with a pointer to another place
            auto skip_name = [&](ssize_t at) {
                while (at < n && b[at]) {
                    if (b[at] >= 0xc0) return at + 2;
                    at += b[at] + 1;
                }
                return at + 1;
            };
            ssize_t at = 12;
            for (int i = word(4); i > 0 && at < n; --i) at = skip_name(at) + 4;
            for (int i = word(6); i > 0 && at < n && !found; --i) {
                at = skip_name(at);
                if (at + 10 > n) break;
                const int type = word(at), size = word(at + 8);
                at += 10;
                if (at + size > n) break;
                if (type == 1 && size == 4) {
                    std::memcpy(&out, b + at, 4);
                    found = true;
                }
                at += size;
            }
        }
    }
    ::close(fd);
    return found;
}

bool resolve(const std::string& host, in_addr& out) {
    if (::inet_pton(AF_INET, host.c_str(), &out) == 1) return true;
    if (host.size() > 6 && host.ends_with(".local")) return resolve_local(host, out);
    addrinfo hints{}, *list = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (::getaddrinfo(host.c_str(), nullptr, &hints, &list) != 0 || !list) return false;
    out = reinterpret_cast<const sockaddr_in*>(list->ai_addr)->sin_addr;
    ::freeaddrinfo(list);
    return true;
}

void prepare_socket(int fd) {
    const int on = 1, idle = 10, interval = 5, count = 3;
    // messages are short and should arrive at once
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    // notices a brick that was switched off
    ::setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
}

} // namespace

struct Connection::State {
    int fd{-1};
    bool socket{false};
    std::atomic<bool> open{false};
    std::string address, error, buffer;
    std::mutex read_lock, write_lock, error_lock;

    ~State() { if (fd >= 0) ::close(fd); }

    void end(const char* why) {
        {
            std::lock_guard lock(error_lock);
            if (open.exchange(false)) error = why;
        }
        if (socket) ::shutdown(fd, SHUT_RDWR); // wakes the other threads
    }
    // Reads what has arrived. False when there is nothing more to come.
    bool fill() {
        char data[2048];
        const ssize_t n = ::read(fd, data, sizeof(data));
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return true;
        if (n <= 0) {
            end("the other side has closed the connection");
            return false;
        }
        buffer.append(data, static_cast<size_t>(n));
        if (buffer.size() > 4 * kMaxLine && buffer.find('\n') == std::string::npos) {
            end("the message is too long");
            return false;
        }
        return true;
    }
    bool wait_line(const Deadline& deadline) {
        while (buffer.find('\n') == std::string::npos && open) {
            // in short steps, because close() of a serial port does not wake poll()
            const int left = deadline.left(), step = left < 0 || left > 200 ? 200 : left;
            if (ready(fd, POLLIN, Deadline(step ? step : 1))) fill();
            else if (left == 0) return false;
        }
        return true;
    }
};

Connection::Connection(int fd, bool socket, std::string address) : state_(std::make_shared<State>()) {
    state_->fd = fd;
    state_->socket = socket;
    state_->open = true;
    state_->address = std::move(address);
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    if (socket) prepare_socket(fd);
}

Connection Connection::failed(std::string error) {
    Connection c;
    c.state_ = std::make_shared<State>();
    c.state_->error = std::move(error);
    return c;
}

bool Connection::is_open() const noexcept { return state_ && state_->open; }

std::string Connection::address() const { return state_ ? state_->address : ""; }

std::string Connection::error() const {
    if (!state_) return "not connected";
    std::lock_guard lock(state_->error_lock);
    return state_->error;
}

bool Connection::send(std::string_view text) {
    if (!is_open() || text.size() > kMaxLine || text.find('\n') != std::string_view::npos) return false;
    const std::string line = std::string(text) + '\n';
    State& s = *state_;
    std::lock_guard lock(s.write_lock);
    const Deadline deadline(10000);
    for (size_t done = 0; done < line.size() && s.open;) {
        const ssize_t n = s.socket ? ::send(s.fd, line.data() + done, line.size() - done, MSG_NOSIGNAL)
                                   : ::write(s.fd, line.data() + done, line.size() - done);
        if (n > 0) done += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else if (n < 0 && errno == EAGAIN) {
            if (!ready(s.fd, POLLOUT, deadline)) s.end("the other side does not read");
        } else s.end("the other side has closed the connection");
    }
    return s.open;
}

bool Connection::wait(int32_t timeout_ms) {
    if (!state_) return true;
    std::lock_guard lock(state_->read_lock);
    return state_->wait_line(Deadline(timeout_ms));
}

std::optional<std::string> Connection::receive(int32_t timeout_ms) {
    if (!state_) return std::nullopt;
    State& s = *state_;
    std::lock_guard lock(s.read_lock);
    // messages that came before the end are still delivered
    if (!s.wait_line(Deadline(timeout_ms))) return std::nullopt;
    const size_t end = s.buffer.find('\n');
    if (end == std::string::npos) return std::nullopt;
    std::string line = s.buffer.substr(0, end);
    s.buffer.erase(0, end + 1);
    if (!line.empty() && line.back() == '\r') line.pop_back(); // from Windows
    return line;
}

void Connection::close() {
    if (state_) state_->end("the connection is closed");
}

Connection Network::connect(const std::string& host, int port, int32_t timeout_ms) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    const Deadline deadline(timeout_ms);
    if (port < 1 || port > 65535) return Connection::failed("the port must be 1 to 65535");
    if (!resolve(host, a.sin_addr)) return Connection::failed(host + " was not found in the network");
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int error = fd < 0 ? errno : 0;
    if (fd >= 0 && ::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) {
        error = errno;
        if (error == EINPROGRESS) {
            socklen_t size = sizeof(error);
            if (!ready(fd, POLLOUT, deadline)) error = ETIMEDOUT;
            else ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size);
        }
    }
    if (error == 0) return {fd, true, to_text(a)};
    if (fd >= 0) ::close(fd);
    if (error == ECONNREFUSED) return Connection::failed("no program is waiting at " + host);
    if (error == ENETUNREACH) return Connection::failed("the brick is not in any network");
    return Connection::failed(host + " does not answer");
}

Connection Network::accept(int port, int32_t timeout_ms) {
    if (port < 1 || port > 65535) return Connection::failed("the port must be 1 to 65535");
    // The port stays open between the calls, so nobody is refused meanwhile.
    static auto& mutex = *new std::mutex;
    static auto& servers = *new std::map<int, int>;
    int server;
    {
        std::lock_guard lock(mutex);
        auto [entry, added] = servers.try_emplace(port, -1);
        if (entry->second < 0) {
            server = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
            const int on = 1;
            ::setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons(static_cast<uint16_t>(port));
            if (::bind(server, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0 || ::listen(server, 8) < 0) {
                ::close(server);
                return Connection::failed("another program uses port " + std::to_string(port));
            }
            entry->second = server;
        }
        server = entry->second;
    }
    const Deadline deadline(timeout_ms);
    while (ready(server, POLLIN, deadline)) {
        sockaddr_in a{};
        socklen_t size = sizeof(a);
        const int fd = ::accept4(server, reinterpret_cast<sockaddr*>(&a), &size, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd >= 0) return {fd, true, to_text(a)};
    }
    return Connection::failed(""); // the time is up
}

std::optional<Bluetooth::Request> Bluetooth::pairing_request() {
    const auto s = net::status();
    if (s.get("bt.request").empty()) return std::nullopt;
    return Request{s.get("bt.request"), s.get("bt.code")};
}

Connection Bluetooth::open_serial() {
    const int fd = ::open(net::kBluetoothSerial, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return Connection::failed("no device is connected to the Bluetooth serial port");
    return {fd, false, net::status().get("bt.device")};
}

} // namespace ev3
