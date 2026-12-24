// Motors, sensors and drawing on a computer, with imaginary files instead of the brick:
//   test/core.sh
#include "../src/display.cpp"

#include "ev3/c_api.h"
#include "ev3/ev3.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <thread>

using namespace ev3;
namespace fs = std::filesystem;

static int failures;
static void check(bool ok, const std::string& text) {
    std::printf("%s %s\n", ok ? "ok   " : "FAIL ", text.c_str());
    failures += !ok;
}

// the error is read after the call
static void check_error(bool ok) { check(ok, last_error()); }

// ---------------------------------------------------------------- imaginary devices

static const fs::path kSys = "/sys/class";
static void write(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::trunc) << text << '\n'; }
static std::string read(const fs::path& path) {
    std::string line;
    std::ifstream in(path);
    std::getline(in, line);
    return line;
}
static fs::path motor(const char* name, const char* port) {
    const fs::path d = kSys / "tacho-motor" / name;
    fs::create_directories(d);
    for (const char* f : {"position", "speed", "command", "stop_action", "speed_sp", "position_sp", "time_sp", "duty_cycle_sp",
                          "ramp_up_sp", "ramp_down_sp", "polarity"}) write(d / f, "0");
    write(d / "address", std::string("ev3-ports:") + port);
    write(d / "driver_name", "lego-ev3-l-motor");
    write(d / "max_speed", "1050");
    write(d / "state", "");
    return d;
}
static fs::path sensor(const char* name, const char* address, const char* driver, const char* mode) {
    const fs::path d = kSys / "lego-sensor" / name;
    fs::create_directories(d);
    write(d / "address", address);
    write(d / "driver_name", driver);
    write(d / "mode", mode);
    write(d / "modes", "US-DIST-CM US-LISTEN  IR-SEEK");
    write(d / "command", "");
    write(d / "decimals", "0");
    write(d / "units", "cm");
    write(d / "num_values", "3");
    for (int i = 0; i < 8; ++i) write(d / ("value" + std::to_string(i)), std::to_string(10 * (i + 1)));
    return d;
}

static void motors() {
    Motor missing(Port::D);
    check_error(!missing.is_connected() && !missing.run(100) && last_error() == "motor D is not connected");
    const fs::path a = motor("motor0", "outA"), b = motor("motor1", "outB");
    Motor left(Port::A, true), right(Port::B);
    check(read(a / "polarity") == "inversed" && last_error().empty(), "reverse");
    write(a / "position", "-123");
    check(left.position() == -123 && left.name() == "lego-ev3-l-motor", "position, name");
    check(left.run(5000) && read(a / "speed_sp") == "1050" && read(a / "command") == "run-forever", "the speed is limited");
    check(left.run_angle(90, 200, Stop::Coast, false) && read(a / "position_sp") == "90" && read(a / "stop_action") == "coast",
          "run_angle");
    write(a / "state", "running ramping");
    check(left.is_running() && !left.is_stalled() && !left.wait(30), "wait with a limit");
    check(!wait_all_stopped({left, right}, 30), "wait_all_stopped with a limit");
    std::thread stopper([&] { std::this_thread::sleep_for(Milliseconds(50)); write(a / "state", "holding"); });
    check(left.wait() && left.is_holding(), "wait for the end");
    stopper.join();

    DriveBase robot(left, right, 56, 114);
    check(robot.drive(100) && read(a / "speed_sp") == "205" && read(b / "speed_sp") == "205", "drive " + read(a / "speed_sp"));
    check(robot.turn(90, 90, Stop::Brake, false) && read(a / "position_sp") == "-183" && read(b / "position_sp") == "183", "turn");
    check_error(!robot.straight(100, 0) && !last_error().empty());
    check(!robot.straight(NAN) && !robot.arc(INFINITY, 5) && !robot.drive(NAN), "impossible numbers");
    write(a / "position", "360");
    write(b / "position", "360");
    robot.reset();
    write(a / "position", "720");
    write(b / "position", "720");
    check(std::abs(robot.distance() - 175.93) < 0.01 && robot.angle() == 0.0, "distance " + std::to_string(robot.distance()));
    check_error(!DriveBase(left, right, 0, 114).straight(10));

    // the files of a removed device fail with ENODEV on the brick, here they are only deleted
    fs::remove_all(b);
    Motor gone(Port::B);
    DriveBase half(left, gone);
    write(a / "command", "");
    check(!half.drive(100) && last_error() == "motor B is not connected" && read(a / "command") == "stop",
          "one motor is missing, the other one stops: " + last_error());
    motor("motor7", "outB");
    check(half.drive(100) && last_error().empty(), "plugged in again");

    int calls = 0;
    std::mutex m;
    left.on_stop([&](int32_t position) { std::lock_guard l(m); calls += position == 720; });
    for (int i = 0; i < 3; ++i) {
        std::this_thread::sleep_for(Milliseconds(250));
        write(a / "state", "running");
        std::this_thread::sleep_for(Milliseconds(250));
        write(a / "state", "");
    }
    std::this_thread::sleep_for(Milliseconds(250));
    {
        std::lock_guard l(m);
        check(calls == 3, "on_stop was called " + std::to_string(calls) + " times");
    }
    for (int i = 0; i < 5; ++i) { // the next command comes at once
        write(a / "state", "running");
        left.run(100);
        write(a / "state", "");
        left.stop();
    }
    std::this_thread::sleep_for(Milliseconds(250));
    std::lock_guard l(m);
    check(calls == 8, "also without a pause: " + std::to_string(calls));
}

static void sensors() {
    const auto start = std::chrono::steady_clock::now();
    Sensor none(Port::S2);
    check(!none.is_connected() && std::chrono::steady_clock::now() - start < Milliseconds(500), "an empty socket is reported at once");
    check_error(none.value() == 0 && last_error() == "sensor 2 is not connected");

    const fs::path s = sensor("sensor0", "ev3-ports:in1", "lego-ev3-us", "US-LISTEN");
    UltrasonicSensor eyes(Port::S1);
    write(s / "decimals", "1");
    write(s / "value0", "1234");
    check(eyes.distance() == 1234 && read(s / "mode") == "US-DIST-CM", "EV3: 123.4 cm");
    write(s / "decimals", "0");
    write(s / "value0", "57");
    check(eyes.distance() == 570, "NXT: 57 cm");
    check(eyes.modes() == std::vector<std::string>{"US-DIST-CM", "US-LISTEN", "IR-SEEK"}, "modes");
    check(eyes.values() == std::vector<int32_t>{57, 20, 30} && eyes.float_value(1) == 20.0f && eyes.units() == "cm", "values");
    check_error(eyes.value(8) == 0 && !last_error().empty());
    InfraredSensor ir(Port::S1);
    write(s / "value3", "-128");
    const auto beacon = ir.beacon(1);
    check(beacon && beacon->heading == 57 && beacon->distance == 20 && !ir.beacon(2) && last_error().empty(), "beacon");
    check(!ir.beacon(0) && !last_error().empty() && ir.button(5) == 0 && !last_error().empty(), "wrong channel");

    sensor("sensor1", "ev3-ports:in3:i2c1", "lego-nxt-us", "US-DIST-CM");
    check(Sensor(Port::S3).name() == "lego-nxt-us", "sensor on the I2C bus");

    // plugged in, the driver comes later
    const fs::path p = kSys / "lego-port/port3";
    fs::create_directories(p);
    for (const char* f : {"mode", "modes", "set_device", "driver_name"}) write(p / f, "auto");
    write(p / "address", "ev3-ports:in4");
    write(p / "status", "ev3-uart");
    std::thread later([] { std::this_thread::sleep_for(Milliseconds(300)); sensor("sensor5", "ev3-ports:in4", "lego-ev3-gyro", "GYRO-ANG"); });
    GyroSensor gyro(Port::S4);
    later.join();
    check(gyro.is_connected() && gyro.angle() == 10, "waits for a sensor that is not ready");
}

static void c_api() {
    char text[100];
    check(!ev3_c_motor_run(2, 100) && ev3_c_error() == EINVAL && ev3_c_last_error(text, sizeof(text)) > 0, text);
    ev3_c_sensor_get_value(-1, 0);
    check(ev3_c_last_error(text, sizeof(text)) > 0, text);
    check(ev3_c_motor_get_position(4) == 720 && ev3_c_error() == 0 && ev3_c_last_error(text, 100) == 0, "success clears the error");
    check(ev3_c_drive_create(4, 7, 56, 114) == -1 && (ev3_c_last_error(text, 100), std::string(text)) == "motor D is not connected", text);
    check(ev3_c_drive_create(4, 4, 56, 114) == -1 && ev3_c_drive_create(4, 5, 0, 114) == -1 && ev3_c_drive_create(4, 5, 56, 114) == 0,
          "robots");
    check(!ev3_c_drive_stop(5, 1) && ev3_c_error() == EINVAL, "unknown robot");
    check(ev3_c_sensor_get_name(0, text, 5) > 5 && std::string(text) == "lego", "a short buffer");
    int32_t values[8];
    check(ev3_c_sensor_get_values(0, values, 2) == 2 && values[1] == 20, "values");
    check(ev3_c_net_call("status", text, sizeof(text)) == -1 && ev3_c_last_error(text, 100) > 0, text);
    check(!ev3_c_net_send(1, "x") && ev3_c_net_accept(0, 1) == -1 && ev3_c_error() != 0, "no connection");
    check(ev3_c_button_wait(20) == -1 && ev3_c_button_get_pressed() == 0, "no buttons");

    std::vector<std::thread> all;
    std::atomic<int> errors{0};
    for (int t = 0; t < 8; ++t)
        all.emplace_back([&, t] {
            for (int i = 0; i < 3000; ++i) {
                if (t % 2) {
                    ev3_c_motor_get_position(7);
                    errors += ev3_c_error() != ENODEV;
                } else {
                    errors += ev3_c_motor_get_position(4) != 720 || ev3_c_error() != 0 || ev3_c_ultrasonic_get_distance(0) != 570;
                }
            }
        });
    for (auto& t : all) t.join();
    check(errors == 0, "eight threads, " + std::to_string(errors) + " errors");
}

// ---------------------------------------------------------------- drawing

static bool at(int x, int y) { return g_picture[y * kStride + x / 8] >> (x % 8) & 1; }
static int count() {
    int n = 0;
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x) n += at(x, y);
    return n;
}

static void drawing() {
    Display::clear();
    Display::rect(10, 10, 20, 5);
    check(count() == 46 && at(10, 10) && at(29, 14) && !at(11, 11), "rectangle");
    Display::rect(-5, -5, 1000, 1000, true);
    check(count() == kWidth * kHeight, "rectangle bigger than the screen");
    Display::rect(1, 1, 176, 126, true, false);
    check(count() == 2 * 178 + 2 * 126, "white rectangle");
    Display::clear();
    Display::line(0, 0, 177, 127);
    check(count() == 178 && at(0, 0) && at(177, 127), "line");
    Display::clear();
    Display::line(-2000000000, 5, 2000000000, 5);
    Display::line(7, 2000000000, 7, -2000000000);
    check(count() == 178 + 127, "very long lines");
    Display::clear();
    Display::circle(50, 50, 10);
    check(at(60, 50) && at(40, 50) && at(50, 60) && at(50, 40) && at(57, 57) && !at(50, 50), "circle");
    Display::circle(50, 50, 10, true);
    const int area = count();
    check(std::abs(area - 346) < 10, "filled circle: " + std::to_string(area) + " pixels");

    // every place with a part of a character, compared with single pixels
    bool same = true;
    for (int x = -9; x < kWidth + 9; ++x) {
        Display::clear();
        Display::text(x, 3, "E");
        for (int i = 0; i < 64; ++i) {
            const int px = x + i % 8;
            if (px >= 0 && px < kWidth) same &= at(px, 3 + i / 8) == (kFont8x8['E' - 32][i / 8] >> (i % 8) & 1);
        }
    }
    check(same, "text at every place");
    Display::clear();
    Display::text(0, 0, "Zlutoucky kun 21 C\nradek");
    const std::vector<uint8_t> plain(g_picture, g_picture + sizeof(g_picture));
    Display::text(0, 0, "Žluťoučký kůň 21 C\nřádek");
    check(std::equal(plain.begin(), plain.end(), g_picture), "letters with accents");
    Display::text(0, 0, "\xC5");
    Display::text(0, 0, "\xF0\x9F\x98\x80 \xFF\x80 \x01");

    const uint8_t picture[] = {0xFF, 0x03, 0x01, 0x02, 0xFF, 0x03}; // 10 x 3
    for (int x = -12; x < kWidth + 3; ++x)
        for (const int y : {-2, 40, 126}) {
            Display::clear();
            Display::bitmap(x, y, 10, 3, picture);
            for (int i = 0; i < 30; ++i) {
                const int px = x + i % 10, py = y + i / 10;
                if (px >= 0 && px < kWidth && py >= 0 && py < kHeight)
                    same &= at(px, py) == (picture[i / 10 * 2 + i % 10 / 8] >> (i % 10 % 8) & 1);
            }
        }
    check(same, "bitmap at every place");

    std::mt19937 random(1);
    const auto number = [&]() -> int {
        static const int special[] = {0, 1, -1, 177, 178, 127, 128, INT32_MAX, INT32_MIN, INT32_MAX - 7, 192};
        return random() % 3 ? static_cast<int>(random() % 400) - 100 : special[random() % std::size(special)];
    };
    for (int i = 0; i < 200000; ++i) {
        const int a = number(), b = number(), c = number(), d = number();
        const bool fill = random() % 2, black = random() % 2;
        switch (random() % 5) {
            case 0: Display::line(a, b, c, d, black); break;
            case 1: Display::rect(a, b, c, d, fill, black); break;
            case 2: Display::circle(a, b, c, fill, black); break;
            case 3: Display::text(a, b, "Ahoj\nsvete", fill); break;
            default: Display::bitmap(a, b, 10, 3, picture);
        }
    }
    check(true, "200000 random drawings");
    Display::update();
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    motors();
    sensors();
    c_api();
    drawing();
    if (argc > 1) { // a picture of the font
        Display::clear();
        std::string text;
        for (int c = 32; c < 127; ++c) (text += static_cast<char>(c)) += (c - 31) % 22 ? "" : "\n";
        Display::text(1, 1, text + "\nPříliš žluťoučký kůň\n21 °C");
        Display::text(1, 80, " Inverze ", true);
        Display::circle(150, 100, 20);
        Display::circle(150, 100, 10, true);
        Display::line(0, 127, 100, 90);
        std::ofstream out(argv[1], std::ios::binary);
        out << "P4\n178 128\n";
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < 184; x += 8) {
                unsigned byte = 0;
                for (int i = 0; i < 8; ++i) byte = byte << 1 | (x + i < kWidth && at(x + i, y));
                out << static_cast<char>(byte);
            }
    }
    std::printf("RESULT %d failures\n", failures);
    std::fflush(stdout);
    ::_exit(failures != 0); // background threads still run
}
