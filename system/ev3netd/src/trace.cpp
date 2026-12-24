// The last commands and events of the Bluetooth chip, for the report. They tell why a
// connection or a pairing has failed, which BlueZ does not. Keys are never stored.
#include "services.hpp"

#include <bit>
#include <cstring>
#include <linux/filter.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace netd {

namespace {

constexpr int kProtocolHci = 1;
constexpr uint16_t kMonitorChannel = 2, kNoDevice = 0xffff;
constexpr uint8_t kCommand = 2, kEvent = 3;

struct HciAddress { sa_family_t family; uint16_t device, channel; };
struct Name { unsigned code; const char* text; };

template <size_t N>
const char* find_name(const Name (&names)[N], unsigned code) {
    for (const auto& n : names) if (n.code == code) return n.text;
    return nullptr;
}

constexpr Name kEvents[] = {
    {0x03, "connected"}, {0x04, "connection request"}, {0x05, "disconnected"}, {0x06, "authenticated"},
    {0x07, "remote name"}, {0x08, "encryption"}, {0x0b, "remote features"}, {0x0f, "command status"},
    {0x16, "PIN request"}, {0x17, "link key request"}, {0x18, "new link key"}, {0x23, "remote features 2"},
    {0x31, "IO capability request"}, {0x32, "IO capability of the other side"}, {0x33, "confirm the code"},
    {0x34, "passkey request"}, {0x36, "pairing ended"}};

constexpr Name kCommands[] = {
    {0x0405, "connect"}, {0x0406, "disconnect"}, {0x0409, "accept connection"}, {0x040a, "reject connection"},
    {0x040b, "link key"}, {0x040c, "no link key"}, {0x040d, "PIN"}, {0x040e, "no PIN"}, {0x0411, "authenticate"},
    {0x0413, "encrypt"}, {0x042b, "IO capability"}, {0x042c, "code confirmed"}, {0x042d, "code refused"},
    {0x0434, "pairing is not allowed"}, {0x0c1a, "visibility"}, {0x0c56, "simple pairing mode"}};

// https://www.bluetooth.com/specifications, volume 1, part F
constexpr Name kReasons[] = {
    {0x00, "success"}, {0x02, "unknown connection"}, {0x04, "the device does not answer"},
    {0x05, "authentication failed"}, {0x06, "the key is missing"}, {0x08, "connection lost"},
    {0x0e, "refused for security reasons"}, {0x10, "timeout"}, {0x13, "ended by the other side"},
    {0x14, "the other side is out of memory"}, {0x15, "the other side is switching off"},
    {0x16, "ended by the brick"}, {0x18, "pairing is not allowed"}, {0x1f, "unspecified error"},
    {0x22, "no response to a radio message"}, {0x25, "encryption is not accepted"},
    {0x29, "pairing with a unit key is not supported"}, {0x2f, "not enough security"},
    {0x37, "simple pairing is not supported"}, {0x38, "the other side is pairing already"}, {0x3d, "bad encryption"}};

std::string reason(unsigned code) {
    char hex[16];
    std::snprintf(hex, sizeof(hex), " (0x%02x)", code);
    const char* text = find_name(kReasons, code);
    return std::string(text ? text : "error") + hex;
}

// How many bytes may be stored; the rest contains a secret
size_t public_part(uint8_t type, unsigned code) {
    if (type == kEvent) return code == 0x18 ? 8 : code == 0x15 ? 2 : 40;
    switch (code) {
        case 0x040b: case 0x040d: case 0x0430: case 0x0c11: case 0x2019: case 0x201a: case 0x2027: return 9;
        default: return 40;
    }
}

} // namespace

void BluetoothTrace::start() {
    if (fd_ >= 0) return;
    fd_ = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, kProtocolHci);
    if (fd_ < 0) return;
    // Only commands and events: the data of a network would cost too much time.
    sock_filter code[] = {BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 0), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kCommand, 1, 0),
                          BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kEvent, 0, 1), BPF_STMT(BPF_RET | BPF_K, 0xffff),
                          BPF_STMT(BPF_RET | BPF_K, 0)};
    const sock_fprog filter{static_cast<unsigned short>(std::size(code)), code};
    const HciAddress a{AF_BLUETOOTH, kNoDevice, kMonitorChannel};
    if (setsockopt(fd_, SOL_SOCKET, SO_ATTACH_FILTER, &filter, sizeof(filter)) < 0 ||
        bind(fd_, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) < 0) {
        log("bluetooth: no trace");
        close(fd_);
        fd_ = -1;
        return;
    }
    loop_.watch(fd_, POLLIN, [this](short) { receive(); });
}

void BluetoothTrace::receive() {
    uint8_t b[1100];
    for (ssize_t n; (n = recv(fd_, b, sizeof(b), 0)) > 0;) {
        // type, device and length, 2 bytes each; then the packet
        const uint8_t type = b[0], *p = b + 6;
        size_t size = static_cast<size_t>(n) - 6;
        if (n < 8 || (type != kCommand && type != kEvent) || (type == kCommand && size < 3)) continue;
        const unsigned code = type == kEvent ? p[0] : p[0] | p[1] << 8;
        const uint8_t* data = p + (type == kEvent ? 2 : 3);
        size -= type == kEvent ? 2 : 3;
        if (type == kEvent) {
            // results of a search, finished commands and packets
            if (code == 0x02 || code == 0x22 || code == 0x2f || code == 0x13 || (code == 0x0e && size >= 4 && data[3] == 0)) continue;
            if (code == 0x05 && size >= 4) log("bluetooth: connection closed: %s", reason(data[3]).c_str());
            if (code == 0x36 && size >= 1) log("bluetooth: pairing: %s", reason(data[0]).c_str());
            if (code == 0x06 && size >= 1 && data[0]) log("bluetooth: authentication: %s", reason(data[0]).c_str());
        }
        const bool event = type == kEvent;
        const char* name = event ? find_name(kEvents, code) : find_name(kCommands, code);
        char text[96];
        timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        std::snprintf(text, sizeof(text), "[%5ld.%03ld] %s %04x %s:", static_cast<long>(now.tv_sec),
                      now.tv_nsec / 1000000, event ? ">" : "<", code, name ? name : "");
        std::string line = text;
        const size_t shown = std::min(size, public_part(type, code) - 2);
        for (size_t i = 0; i < shown; ++i) {
            std::snprintf(text, sizeof(text), " %02x", data[i]);
            line += text;
        }
        if (shown < size) line += " ...";
        lines_.push_back(std::move(line));
        if (lines_.size() > 300) lines_.pop_front();
    }
}

std::string BluetoothTrace::text() const {
    std::string out;
    for (const auto& l : lines_) out += l + "\n";
    return out;
}

} // namespace netd
