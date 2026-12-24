// The brick answers to <hostname>.local (multicast DNS, RFC 6762) and to the search
// of the Java class BrickFinder on the UDP port 3016.
#include "services.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

namespace netd {

static constexpr const char* kGroup = "224.0.0.251";

static int udp_socket(uint16_t port) {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    const int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &on, sizeof(on));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) {
        log("cannot open the UDP port %u: %s", port, std::strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

void Names::start() {
    mdns_ = udp_socket(5353);
    if (mdns_ >= 0) {
        const unsigned char ttl = 255, loop = 0;
        setsockopt(mdns_, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
        setsockopt(mdns_, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
        loop_.watch(mdns_, POLLIN, [this](short) { on_mdns(); });
    }
    discovery_ = udp_socket(3016);
    if (discovery_ >= 0) loop_.watch(discovery_, POLLIN, [this](short) { on_discovery(); });
    addresses_changed();
}

void Names::addresses_changed() {
    if (mdns_ < 0) return;
    std::vector<std::string> now;
    for (const auto& a : iface::addresses()) {
        const std::string key = a.name + a.ip;
        now.push_back(key);
        if (std::find(joined_.begin(), joined_.end(), key) != joined_.end()) continue;
        ip_mreqn m{};
        inet_pton(AF_INET, kGroup, &m.imr_multiaddr);
        m.imr_ifindex = a.index;
        setsockopt(mdns_, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof(m));
        if (setsockopt(mdns_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)) < 0)
            log("mdns: %s: %s", a.name.c_str(), std::strerror(errno));
        send(a, 0, nullptr, 0); // announce
    }
    joined_ = std::move(now);
}

void Names::send(const iface::Address& address, uint16_t id, const void* to, size_t to_size) {
    std::string p;
    auto u16 = [&](unsigned v) { p += static_cast<char>(v >> 8); p += static_cast<char>(v); };
    const std::string host = config_.hostname.substr(0, 63);
    auto name = [&] {
        p += static_cast<char>(host.size());
        p += host;
        p += std::string("\5local\0", 7);
    };
    const bool legacy = id != 0; // asked by a simple resolver, which needs its question back
    u16(id); u16(0x8400); u16(legacy ? 1 : 0); u16(1); u16(0); u16(0);
    if (legacy) { name(); u16(1); u16(1); }
    name();
    u16(1);                       // A
    u16(legacy ? 1 : 0x8001);     // IN, the only owner of the name
    u16(0); u16(legacy ? 10 : 120);
    u16(4);
    in_addr ip{};
    inet_pton(AF_INET, address.ip.c_str(), &ip);
    p.append(reinterpret_cast<const char*>(&ip), 4);

    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(5353);
    inet_pton(AF_INET, kGroup, &group.sin_addr);
    ip_mreqn out{};
    out.imr_ifindex = address.index;
    setsockopt(mdns_, IPPROTO_IP, IP_MULTICAST_IF, &out, sizeof(out));
    if (!to) { to = &group; to_size = sizeof(group); }
    (void)!sendto(mdns_, p.data(), p.size(), 0, static_cast<const sockaddr*>(to), static_cast<socklen_t>(to_size));
}

static ssize_t receive(int fd, char* buf, size_t size, sockaddr_in& from, int& index) {
    char control[128];
    iovec io{buf, size};
    msghdr m{};
    m.msg_name = &from;
    m.msg_namelen = sizeof(from);
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = control;
    m.msg_controllen = sizeof(control);
    const ssize_t n = recvmsg(fd, &m, 0);
    index = 0;
    for (cmsghdr* c = CMSG_FIRSTHDR(&m); n >= 0 && c; c = CMSG_NXTHDR(&m, c)) {
        if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO) continue;
        in_pktinfo info;
        std::memcpy(&info, CMSG_DATA(c), sizeof(info));
        index = info.ipi_ifindex;
    }
    return n;
}

void Names::on_mdns() {
    unsigned char b[1500];
    sockaddr_in from{};
    int index = 0;
    const ssize_t size = receive(mdns_, reinterpret_cast<char*>(b), sizeof(b), from, index);
    if (size < 12 || (b[2] & 0x80)) return; // not a question
    const size_t n = static_cast<size_t>(size);
    const unsigned questions = b[4] << 8 | b[5];
    size_t at = 12;
    for (unsigned q = 0; q < questions; ++q) {
        std::string asked;
        size_t i = at, end = 0;
        for (int steps = 0; steps < 64 && i < n; ++steps) {
            const unsigned len = b[i];
            if (len == 0) { if (!end) end = i + 1; break; }
            if ((len & 0xC0) == 0xC0) {
                if (i + 1 >= n) return;
                if (!end) end = i + 2;
                i = (len & 0x3F) << 8 | b[i + 1];
                continue;
            }
            if (i + 1 + len > n) return;
            asked.append(reinterpret_cast<char*>(b + i + 1), len);
            asked += '.';
            i += 1 + len;
        }
        if (!end || end + 4 > n) return;
        const unsigned type = b[end] << 8 | b[end + 1];
        at = end + 4;
        if ((type != 1 && type != 255) || strcasecmp(asked.c_str(), (config_.hostname + ".local.").c_str()) != 0)
            continue;
        const bool legacy = ntohs(from.sin_port) != 5353;
        for (const auto& a : iface::addresses()) {
            if (a.index != index) continue;
            if (legacy) send(a, static_cast<uint16_t>(b[0] << 8 | b[1]), &from, sizeof(from));
            else send(a, 0, nullptr, 0);
        }
        return;
    }
}

// "find <name or *> <address> <port> <hops>" is answered with the name of the brick
void Names::on_discovery() {
    char buf[128];
    sockaddr_in from{};
    int index = 0;
    const ssize_t n = receive(discovery_, buf, sizeof(buf) - 1, from, index);
    if (n <= 0) return;
    buf[n] = '\0';
    char name[64], address[32];
    unsigned port = 0;
    if (std::sscanf(buf, "find %63s %31s %u", name, address, &port) != 3 || port == 0 || port > 65535) return;
    if (std::strcmp(name, "*") != 0 && strcasecmp(name, config_.hostname.c_str()) != 0) return;
    // Only the sender gets an answer, whatever address the message has.
    from.sin_port = htons(static_cast<uint16_t>(port));
    (void)!sendto(discovery_, config_.hostname.data(), config_.hostname.size(), 0,
                  reinterpret_cast<sockaddr*>(&from), sizeof(from));
}

} // namespace netd
