#include "ev3/net.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace ev3::net {

namespace {

constexpr const char* kSocket = "/run/ev3/net.sock";

// Control characters, tabs and % travel as %XX.
std::string escape(const std::string& text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : text) {
        if (c >= 0x20 && c != 0x7F && c != '%') {
            out += static_cast<char>(c);
            continue;
        }
        out += '%';
        out += hex[c >> 4];
        out += hex[c & 15];
    }
    return out;
}

std::string unescape(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            out += static_cast<char>(std::strtol(text.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> out;
    for (size_t start = 0;;) {
        const size_t end = text.find(separator, start);
        out.push_back(text.substr(start, end - start));
        if (end == std::string::npos) return out;
        start = end + 1;
    }
}

} // namespace

Result call(const std::vector<std::string>& words, Milliseconds timeout) {
    Result r;
    const int fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::strcpy(address.sun_path, kSocket);
    if (fd < 0 || ::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        if (fd >= 0) ::close(fd);
        r.error = "the network service is not running";
        return r;
    }
    std::string text;
    for (const auto& w : words) {
        if (!text.empty()) text += '\t';
        text += escape(w);
    }
    ::send(fd, text.data(), text.size(), MSG_NOSIGNAL);

    std::string answer;
    pollfd p{fd, POLLIN, 0};
    int ready;
    do ready = ::poll(&p, 1, static_cast<int>(timeout.count()));
    while (ready < 0 && errno == EINTR);
    if (ready > 0) {
        answer.resize(65536);
        const ssize_t n = ::recv(fd, answer.data(), answer.size(), 0);
        answer.resize(n > 0 ? static_cast<size_t>(n) : 0);
    }
    ::close(fd);

    if (!answer.starts_with("ok\n")) {
        const size_t tab = answer.find('\t');
        r.error = tab == std::string::npos ? "the network service does not answer"
                                           : unescape(answer.substr(tab + 1, answer.find('\n') - tab - 1));
        return r;
    }
    r.ok = true;
    for (const auto& line : split(answer.substr(3), '\n')) {
        if (line.empty()) continue;
        auto& row = r.rows.emplace_back(split(line, '\t'));
        for (auto& field : row) field = unescape(field);
    }
    return r;
}

Status::Status(const Result& result) {
    for (const auto& row : result.rows)
        if (row.size() >= 2) values_[row[0]] = row[1];
}

const std::string& Status::get(const std::string& key) const {
    static const std::string none;
    const auto it = values_.find(key);
    return it == values_.end() ? none : it->second;
}

Status status() { return Status(call({"status"}, Milliseconds(5000))); }

std::vector<WifiNetwork> wifi_networks(const Result& result) {
    std::vector<WifiNetwork> out;
    for (const auto& r : result.rows)
        if (r.size() >= 5)
            out.push_back({r[0], std::atoi(r[1].c_str()), r[2] == "1", r[3] == "1", r[4] == "1"});
    return out;
}

std::vector<WifiNetwork> wifi_scan() { return wifi_networks(call({"wifi", "scan"})); }

Result wifi_connect(const std::string& ssid, const std::string& password) {
    return call({"wifi", "connect", ssid, password});
}

Result wifi_disconnect() { return call({"wifi", "disconnect"}); }

std::vector<BluetoothDevice> bluetooth_devices(const Result& result) {
    std::vector<BluetoothDevice> out;
    for (const auto& r : result.rows)
        if (r.size() >= 7) out.push_back({r[0], r[1], r[5], r[2] == "1", r[3] == "1", r[6] == "1", std::atoi(r[4].c_str())});
    return out;
}

std::vector<BluetoothDevice> bluetooth_scan() { return bluetooth_devices(call({"bt", "scan"})); }
Result bluetooth_pair(const std::string& address) { return call({"bt", "pair", address}); }

Result bluetooth_connect(const std::string& address, const std::string& service) {
    return call({"bt", "connect", address, service});
}

Result bluetooth_disconnect(const std::string& address) { return call({"bt", "disconnect", address}); }

} // namespace ev3::net
