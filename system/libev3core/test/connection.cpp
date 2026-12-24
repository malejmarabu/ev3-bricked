// Messages between two ends on this computer:
//   g++ -std=c++20 -I../include connection.cpp -L<libev3core> -lev3core -lpthread
#include "ev3/net.hpp"

#include <arpa/inet.h>
#include <cstdio>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using ev3::Connection;
using ev3::Network;

static int failures;
static void check(bool ok, const char* text) {
    std::printf("%s %s\n", ok ? "ok   " : "FAIL ", text);
    failures += !ok;
}

static double seconds(auto f) {
    const auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

int main() {
    constexpr int port = 5907;
    check(!Network::accept(port, 10), "nobody connects");
    Connection a = Network::connect("localhost", port, 1000), b = Network::accept(port, 1000);
    check(a && b && b.address() == "127.0.0.1", "connected");
    check(a.send("first") && a.send("") && a.send("third"), "send");
    check(b.receive(1000) == "first" && b.receive(1000) == "" && b.receive(1000) == "third", "every message is separate");
    check(!b.receive(50) && b.is_open(), "time is up");
    check(!a.send("two\nlines") && a.is_open(), "a new line is refused");

    const std::string big(16000, 'x');
    std::thread writer([&] { for (int i = 0; i < 200; ++i) a.send(big); });
    bool same = true;
    for (int i = 0; i < 200; ++i) same &= b.receive(5000) == big;
    writer.join();
    check(same, "3 MB in long messages");
    check(!a.send(big + "x") && a.is_open(), "a message that is too long");

    std::thread closer([&] { usleep(200000); b.close(); });
    check(seconds([&] { check(!b.receive() && !b.is_open(), "close() ends a waiting receive()"); }) < 1, "at once");
    closer.join();

    Connection c = Network::connect("127.0.0.1", port, 1000), d = Network::accept(port, 1000);
    c.send("the last one");
    c.close();
    check(d.receive(1000) == "the last one", "a message before the end is delivered");
    const bool ended = !d.receive(1000) && !d.is_open();
    check(ended && !d.error().empty(), d.error().c_str());

    // a telnet program on Windows ends lines with \r\n and may send only a part of a line
    const int raw = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    check(connect(raw, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0, "plain socket");
    Connection e = Network::accept(port, 1000);
    (void)!write(raw, "he", 2);
    check(!e.receive(50), "half of a message");
    (void)!write(raw, "llo\r\n", 5);
    check(e.receive(1000) == "hello", "a line from Windows");
    close(raw);

    check(Network::connect("127.0.0.1", 5908, 500).error().find("no program") == 0, "nobody listens");
    const Connection lost = Network::connect("missing-brick.local", port, 500);
    check(!lost, lost.error().c_str());
    check(!Connection().receive(10) && !Connection().send("x"), "an empty connection");
    std::printf("RESULT %d failures\n", failures);
    return failures != 0;
}
