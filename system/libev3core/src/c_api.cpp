#include "ev3/c_api.h"
#include "ev3/ev3.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

namespace {

using ev3::Button, ev3::DevicePort, ev3::DriveBase, ev3::Motor, ev3::Port, ev3::Sensor, ev3::Stop;

void set_error(int code, std::string text) { ev3::detail::error() = {code, "", -1, std::move(text)}; }

int copy_text(std::string_view text, char* out, size_t size) {
    if (!out || size == 0) return -1;
    const size_t n = std::min(text.size(), size - 1);
    std::memcpy(out, text.data(), n);
    out[n] = '\0';
    return static_cast<int>(text.size());
}

std::string_view text_or_empty(const char* text) { return text ? text : ""; }

// Objects are never destroyed: other threads may use them when the program ends.
std::mutex& registry() {
    static std::mutex& m = *new std::mutex;
    return m;
}

// Calls f with the object for the port, which is made when it is used for the first time.
template <typename D, typename F>
auto use(int port, F f) {
    static auto& all = *new std::array<std::unique_ptr<D>, 8>;
    using R = std::invoke_result_t<F, D&>;
    constexpr bool is_motor = std::is_same_v<D, Motor>, is_sensor = std::is_base_of_v<Sensor, D>;
    if (port < (is_motor ? 4 : 0) || port > (is_sensor ? 3 : 7)) {
        set_error(EINVAL, is_motor ? "motors can be only in the ports A to D"
                                   : is_sensor ? "sensors can be only in the ports 1 to 4" : "unknown port");
        return R();
    }
    D* device;
    {
        std::lock_guard lock(registry());
        auto& slot = all[static_cast<size_t>(port)];
        if (!slot) {
            if constexpr (is_sensor) slot = std::make_unique<D>(static_cast<Port>(port), ev3::Milliseconds(0));
            else slot = std::make_unique<D>(static_cast<Port>(port));
        }
        device = slot.get();
    }
    return f(*device);
}

// Drives are never removed, their number is an index.
std::vector<std::unique_ptr<DriveBase>>& drives() {
    static auto& all = *new std::vector<std::unique_ptr<DriveBase>>;
    return all;
}

template <typename F>
auto with_drive(int number, F f) {
    DriveBase* d = nullptr;
    {
        std::lock_guard lock(registry());
        if (number >= 0 && static_cast<size_t>(number) < drives().size()) d = drives()[static_cast<size_t>(number)].get();
    }
    if (d) return f(*d);
    set_error(EINVAL, "this drive does not exist");
    return std::invoke_result_t<F, DriveBase&>();
}

std::string join(const std::vector<std::string>& words) {
    std::string text;
    for (const auto& w : words) (text += text.empty() ? "" : " ") += w;
    return text;
}

Stop stop(int action) { return static_cast<Stop>(action & 0xFF); }

} // namespace

extern "C" {

int ev3_c_error(void) { return ev3::detail::error().code; }
int ev3_c_last_error(char* out_buf, size_t max_len) { return copy_text(ev3::last_error(), out_buf, max_len); }

// ---------------------------------------------------------------- motors

bool ev3_c_motor_connected(int port) {
    return use<Motor>(port, [](auto& m) { return m.is_connected(); });
}
int ev3_c_motor_get_name(int port, char* out_buf, size_t max_len) {
    return use<Motor>(port, [&](auto& m) { return copy_text(m.name(), out_buf, max_len); });
}
int32_t ev3_c_motor_get_position(int port) { return use<Motor>(port, [](auto& m) { return m.position(); }); }
int32_t ev3_c_motor_get_speed(int port) { return use<Motor>(port, [](auto& m) { return m.speed(); }); }
int32_t ev3_c_motor_get_max_speed(int port) { return use<Motor>(port, [](auto& m) { return m.max_speed(); }); }
bool ev3_c_motor_is_running(int port) { return use<Motor>(port, [](auto& m) { return m.is_running(); }); }
bool ev3_c_motor_is_stalled(int port) { return use<Motor>(port, [](auto& m) { return m.is_stalled(); }); }
bool ev3_c_motor_is_holding(int port) { return use<Motor>(port, [](auto& m) { return m.is_holding(); }); }
bool ev3_c_motor_set_reverse(int port, bool reverse) {
    return use<Motor>(port, [&](auto& m) { return m.set_reverse(reverse); });
}
bool ev3_c_motor_set_ramp(int port, int32_t up_ms, int32_t down_ms) {
    return use<Motor>(port, [&](auto& m) { return m.set_ramp(up_ms, down_ms); });
}
bool ev3_c_motor_run(int port, int32_t speed) {
    return use<Motor>(port, [&](auto& m) { return m.run(speed); });
}
bool ev3_c_motor_run_direct(int port, int32_t power) {
    return use<Motor>(port, [&](auto& m) { return m.run_direct(power); });
}
bool ev3_c_motor_run_angle(int port, int32_t angle, int32_t speed, int stop_action) {
    return use<Motor>(port, [&](auto& m) { return m.run_angle(angle, speed, stop(stop_action), false); });
}
bool ev3_c_motor_run_target(int port, int32_t position, int32_t speed, int stop_action) {
    return use<Motor>(port, [&](auto& m) { return m.run_target(position, speed, stop(stop_action), false); });
}
bool ev3_c_motor_run_time(int port, int32_t time_ms, int32_t speed, int stop_action) {
    return use<Motor>(port, [&](auto& m) { return m.run_time(time_ms, speed, stop(stop_action), false); });
}
bool ev3_c_motor_stop(int port, int stop_action) {
    return use<Motor>(port, [&](auto& m) { return m.stop(stop(stop_action)); });
}
bool ev3_c_motor_reset_position(int port, int32_t position) {
    return use<Motor>(port, [&](auto& m) { return m.reset_position(position); });
}
bool ev3_c_motor_wait(int port, int32_t timeout_ms) {
    return use<Motor>(port, [&](auto& m) { return m.wait(timeout_ms); });
}
bool ev3_c_motor_wait_all(int motors, int32_t timeout_ms) {
    const auto end = std::chrono::steady_clock::now() + ev3::Milliseconds(timeout_ms);
    ev3::detail::error().code = 0;
    for (int i = 0; i < 4; ++i) {
        if (!(motors >> i & 1)) continue;
        const auto left = std::chrono::ceil<ev3::Milliseconds>(end - std::chrono::steady_clock::now()).count();
        if (!ev3_c_motor_wait(4 + i, timeout_ms > 0 ? static_cast<int32_t>(std::max<int64_t>(left, 1)) : 0)) return false;
    }
    return true;
}
int ev3_c_motor_wait_stops(int port, int seen, int32_t timeout_ms) {
    return use<Motor>(port, [&](auto& m) {
        ev3::detail::error().code = 0;
        return Motor::wait_stops(m.port(), seen, timeout_ms);
    });
}

// ---------------------------------------------------------------- sensors

bool ev3_c_sensor_connected(int port) {
    return use<Sensor>(port, [](auto& s) { return s.is_connected(); });
}
bool ev3_c_sensor_open(int port, int32_t timeout_ms) {
    return use<Sensor>(port, [&](auto& s) {
        if (s.is_connected()) return true;
        Sensor(s.port(), ev3::Milliseconds(timeout_ms)); // waits and reports the error
        return ev3_c_error() == 0;
    });
}
int ev3_c_sensor_get_name(int port, char* out_buf, size_t max_len) {
    return use<Sensor>(port, [&](auto& s) { return copy_text(s.name(), out_buf, max_len); });
}
int ev3_c_sensor_get_mode(int port, char* out_buf, size_t max_len) {
    return use<Sensor>(port, [&](auto& s) { return copy_text(s.mode(), out_buf, max_len); });
}
bool ev3_c_sensor_set_mode(int port, const char* name) {
    return use<Sensor>(port, [&](auto& s) { return s.set_mode(text_or_empty(name)); });
}
int ev3_c_sensor_get_modes(int port, char* out_buf, size_t max_len) {
    return use<Sensor>(port, [&](auto& s) { return copy_text(join(s.modes()), out_buf, max_len); });
}
bool ev3_c_sensor_command(int port, const char* name) {
    return use<Sensor>(port, [&](auto& s) { return s.command(text_or_empty(name)); });
}
int ev3_c_sensor_get_units(int port, char* out_buf, size_t max_len) {
    return use<Sensor>(port, [&](auto& s) { return copy_text(s.units(), out_buf, max_len); });
}
int32_t ev3_c_sensor_get_value(int port, int index) {
    return use<Sensor>(port, [&](auto& s) { return s.value(index); });
}
float ev3_c_sensor_get_float_value(int port, int index) {
    return use<Sensor>(port, [&](auto& s) { return s.float_value(index); });
}
size_t ev3_c_sensor_get_values(int port, int32_t* out_values, size_t max_count) {
    const auto all = use<Sensor>(port, [](auto& s) { return s.values(); });
    const size_t count = out_values ? std::min(all.size(), max_count) : 0;
    std::copy_n(all.begin(), count, out_values);
    return count;
}
int ev3_c_sensor_detect_type(int port) {
    if (!ev3_c_sensor_connected(port)) return 0;
    const std::string name = use<Sensor>(port, [](auto& s) { return s.name(); });
    static constexpr struct { std::string_view part; int type; } types[] = {
        {"touch", 1}, {"color", 2}, {"-us", 3}, {"gyro", 4}, {"ev3-ir", 5}, {"nxt-light", 6}, {"nxt-sound", 7}};
    for (const auto& t : types)
        if (name.find(t.part) != std::string::npos) return t.type;
    return 99;
}
bool ev3_c_touch_is_pressed(int port) {
    return use<ev3::TouchSensor>(port, [](auto& s) { return s.is_pressed(); });
}
int ev3_c_color_get_color(int port) {
    return use<ev3::ColorSensor>(port, [](auto& s) { return static_cast<int>(s.color()); });
}
int32_t ev3_c_color_get_reflected(int port) {
    return use<ev3::ColorSensor>(port, [](auto& s) { return s.reflected(); });
}
int32_t ev3_c_color_get_ambient(int port) {
    return use<ev3::ColorSensor>(port, [](auto& s) { return s.ambient(); });
}
bool ev3_c_color_get_rgb(int port, int32_t* red, int32_t* green, int32_t* blue) {
    const auto v = use<ev3::ColorSensor>(port, [](auto& s) { return s.rgb(); });
    *red = v.red; *green = v.green; *blue = v.blue;
    return ev3_c_error() == 0;
}
int32_t ev3_c_ultrasonic_get_distance(int port) {
    return use<ev3::UltrasonicSensor>(port, [](auto& s) { return s.distance(); });
}
bool ev3_c_ultrasonic_is_other_sensor_present(int port) {
    return use<ev3::UltrasonicSensor>(port, [](auto& s) { return s.is_other_sensor_present(); });
}
int32_t ev3_c_gyro_get_angle(int port) {
    return use<ev3::GyroSensor>(port, [](auto& s) { return s.angle(); });
}
int32_t ev3_c_gyro_get_rate(int port) {
    return use<ev3::GyroSensor>(port, [](auto& s) { return s.rate(); });
}
bool ev3_c_gyro_reset(int port) {
    return use<ev3::GyroSensor>(port, [](auto& s) { return s.reset(); });
}
int32_t ev3_c_infrared_get_proximity(int port) {
    return use<ev3::InfraredSensor>(port, [](auto& s) { return s.proximity(); });
}
bool ev3_c_infrared_get_beacon(int port, int channel, int32_t* heading, int32_t* distance) {
    const auto b = use<ev3::InfraredSensor>(port, [&](auto& s) { return s.beacon(channel); });
    *heading = b ? b->heading : 0;
    *distance = b ? b->distance : 0;
    return b.has_value();
}
int ev3_c_infrared_get_button(int port, int channel) {
    return use<ev3::InfraredSensor>(port, [&](auto& s) { return s.button(channel); });
}
float ev3_c_light_get_reflected(int port) {
    return use<ev3::LightSensor>(port, [](auto& s) { return s.reflected(); });
}
float ev3_c_light_get_ambient(int port) {
    return use<ev3::LightSensor>(port, [](auto& s) { return s.ambient(); });
}
float ev3_c_loudness_get_level(int port) {
    return use<ev3::SoundSensor>(port, [](auto& s) { return s.level(); });
}

// ---------------------------------------------------------------- sockets

int ev3_c_port_get_status(int port, char* out_buf, size_t max_len) {
    return use<DevicePort>(port, [&](auto& p) { return copy_text(p.status(), out_buf, max_len); });
}
int ev3_c_port_get_mode(int port, char* out_buf, size_t max_len) {
    return use<DevicePort>(port, [&](auto& p) { return copy_text(p.mode(), out_buf, max_len); });
}
bool ev3_c_port_set_mode(int port, const char* name) {
    return use<DevicePort>(port, [&](auto& p) { return p.set_mode(text_or_empty(name)); });
}

// ---------------------------------------------------------------- drives

int ev3_c_drive_create(int left_port, int right_port, double wheel_diameter, double axle_track) {
    // position() reports a missing motor
    const auto find = [](int port) { return use<Motor>(port, [](auto& m) { m.position(); return &m; }); };
    Motor* left = find(left_port);
    if (ev3_c_error()) return -1;
    Motor* right = find(right_port);
    if (ev3_c_error()) return -1;
    if (left == right) return set_error(EINVAL, "a robot needs two motors"), -1;
    if (!(wheel_diameter > 0.0) || !(axle_track > 0.0))
        return set_error(EINVAL, "the sizes of a robot must be greater than zero"), -1;
    auto drive = std::make_unique<DriveBase>(*left, *right, wheel_diameter, axle_track);
    std::lock_guard lock(registry());
    drives().push_back(std::move(drive));
    return static_cast<int>(drives().size()) - 1;
}
bool ev3_c_drive_run(int drive, double speed, double turn_rate) {
    return with_drive(drive, [&](auto& d) { return d.drive(speed, turn_rate); });
}
bool ev3_c_drive_straight(int drive, double distance, double speed, int stop_action) {
    return with_drive(drive, [&](auto& d) { return d.straight(distance, speed, stop(stop_action), false); });
}
bool ev3_c_drive_turn(int drive, double angle, double turn_rate, int stop_action) {
    return with_drive(drive, [&](auto& d) { return d.turn(angle, turn_rate, stop(stop_action), false); });
}
bool ev3_c_drive_arc(int drive, double radius, double angle, double speed, int stop_action) {
    return with_drive(drive, [&](auto& d) { return d.arc(radius, angle, speed, stop(stop_action), false); });
}
bool ev3_c_drive_stop(int drive, int stop_action) {
    return with_drive(drive, [&](auto& d) { return d.stop(stop(stop_action)); });
}
bool ev3_c_drive_is_running(int drive) { return with_drive(drive, [](auto& d) { return d.is_running(); }); }
bool ev3_c_drive_wait(int drive, int32_t timeout_ms) {
    return with_drive(drive, [&](auto& d) { return d.wait(timeout_ms); });
}
double ev3_c_drive_get_distance(int drive) { return with_drive(drive, [](auto& d) { return d.distance(); }); }
double ev3_c_drive_get_angle(int drive) { return with_drive(drive, [](auto& d) { return d.angle(); }); }
void ev3_c_drive_reset(int drive) { with_drive(drive, [](auto& d) { d.reset(); }); }

// ---------------------------------------------------------------- lights, buttons, battery

void ev3_c_led_set(int left, int right) {
    ev3::Leds::set(static_cast<ev3::LedColor>(left & 3), static_cast<ev3::LedColor>(right & 3));
}
void ev3_c_led_set_trigger(const char* name) { ev3::Leds::set_trigger(text_or_empty(name)); }

int ev3_c_button_get_pressed(void) { return static_cast<int>(ev3::Buttons::mask()); }
int ev3_c_button_wait(int32_t timeout_ms) {
    const auto button = ev3::Buttons::wait(timeout_ms);
    return button ? static_cast<int>(*button) : -1;
}
int ev3_c_button_wait_event(int32_t timeout_ms) {
    bool pressed = false;
    const auto button = ev3::Buttons::wait_event(pressed, timeout_ms);
    return button ? static_cast<int>(*button) + (pressed ? 16 : 0) : -1;
}

int32_t ev3_c_battery_get_voltage_mv(void) { return ev3::Battery::voltage_mv(); }
int32_t ev3_c_battery_get_current_ma(void) { return ev3::Battery::current_ma(); }
int32_t ev3_c_battery_get_percentage(void) { return ev3::Battery::percentage(); }
bool ev3_c_battery_is_rechargeable(void) { return ev3::Battery::is_rechargeable(); }
int ev3_c_board_hw_rev(char* out_buf, size_t max_len) { return copy_text(ev3::Board::hw_rev(), out_buf, max_len); }
int ev3_c_board_serial_num(char* out_buf, size_t max_len) { return copy_text(ev3::Board::serial_num(), out_buf, max_len); }

// ---------------------------------------------------------------- sound

void ev3_c_sound_beep(int count) { ev3::Sound::beep(count); }
void ev3_c_sound_play_tone(int32_t frequency_hz, int32_t time_ms, int32_t volume) {
    ev3::Sound::play_tone(frequency_hz, time_ms, volume);
}
void ev3_c_sound_start_tone(int32_t frequency_hz, int32_t time_ms, int32_t volume) {
    ev3::Sound::play_tone(frequency_hz, time_ms, volume, false);
}
bool ev3_c_sound_play_file(const char* path) { return ev3::Sound::play_file(text_or_empty(path)); }
bool ev3_c_sound_start_file(const char* path) { return ev3::Sound::play_file(text_or_empty(path), false); }
bool ev3_c_sound_is_playing(void) { return ev3::Sound::is_playing(); }
bool ev3_c_sound_wait(int32_t timeout_ms) { return ev3::Sound::wait(timeout_ms); }
void ev3_c_sound_stop(void) { ev3::Sound::stop(); }
int ev3_c_sound_last_error(char* out_buf, size_t max_len) { return copy_text(ev3::Sound::last_error(), out_buf, max_len); }
int32_t ev3_c_sound_get_volume(void) { return ev3::Sound::volume(); }
void ev3_c_sound_set_volume(int32_t percent) { ev3::Sound::set_volume(percent); }

// ---------------------------------------------------------------- display

bool ev3_c_display_is_available(void) { return ev3::Display::is_available(); }
void ev3_c_display_clear(void) { ev3::Display::clear(); }
void ev3_c_display_update(void) { ev3::Display::update(); }
void ev3_c_display_text(int x, int y, const char* text, bool invert) {
    ev3::Display::text(x, y, text_or_empty(text), invert);
}
void ev3_c_display_pixel(int x, int y, bool black) { ev3::Display::pixel(x, y, black); }
void ev3_c_display_line(int x0, int y0, int x1, int y1, bool black) { ev3::Display::line(x0, y0, x1, y1, black); }
void ev3_c_display_rect(int x, int y, int width, int height, bool fill, bool black) {
    ev3::Display::rect(x, y, width, height, fill, black);
}
void ev3_c_display_circle(int x, int y, int radius, bool fill, bool black) {
    ev3::Display::circle(x, y, radius, fill, black);
}
void ev3_c_display_bitmap(int x, int y, int width, int height, const uint8_t* data) {
    ev3::Display::bitmap(x, y, width, height, data);
}
void ev3_c_display_show(const uint8_t* picture, int first_row, int last_row) {
    ev3::Display::show(picture, first_row, last_row);
}

// ---------------------------------------------------------------- network

int ev3_c_net_call(const char* request, char* out_buf, size_t max_len) {
    set_error(0, "");
    std::vector<std::string> words(1);
    for (const char c : text_or_empty(request)) {
        if (c == '\t') words.emplace_back();
        else words.back() += c;
    }
    const auto result = ev3::net::call(words);
    if (!result) {
        set_error(EIO, result.error);
        copy_text("", out_buf, max_len);
        return -1;
    }
    std::string text;
    for (const auto& row : result.rows) {
        std::string line;
        for (const auto& field : row) (line += &field == &row.front() ? "" : "\t") += field;
        if (text.size() + line.size() + 2 > max_len) break; // only whole lines
        (text += line) += '\n';
    }
    return copy_text(text, out_buf, max_len);
}

static std::map<int, ev3::Connection>& connections() {
    static auto& all = *new std::map<int, ev3::Connection>;
    return all;
}

static int add_connection(const ev3::Connection& c) {
    set_error(0, "");
    if (!c) {
        if (const std::string error = c.error(); !error.empty()) set_error(ENOTCONN, error);
        return -1;
    }
    static int last = 0;
    std::lock_guard lock(registry());
    connections().emplace(++last, c);
    return last;
}

// A copy shares the connection, so another thread may close it meanwhile.
static ev3::Connection connection(int number) {
    set_error(0, "");
    std::lock_guard lock(registry());
    const auto c = connections().find(number);
    return c == connections().end() ? ev3::Connection() : c->second;
}

int ev3_c_net_connect(const char* host, int port, int32_t timeout_ms) {
    return add_connection(ev3::Network::connect(host ? host : "", port, timeout_ms));
}
int ev3_c_net_accept(int port, int32_t timeout_ms) { return add_connection(ev3::Network::accept(port, timeout_ms)); }
int ev3_c_net_open_serial(void) { return add_connection(ev3::Bluetooth::open_serial()); }
bool ev3_c_net_send(int number, const char* text) {
    auto c = connection(number);
    const bool ok = text && c.send(text);
    if (!ok && c.is_open()) set_error(EINVAL, "a message must be one line of at most 16000 bytes");
    else if (!ok) set_error(ENOTCONN, c.error());
    return ok;
}
bool ev3_c_net_wait(int number, int32_t timeout_ms) { return connection(number).wait(timeout_ms); }
int ev3_c_net_receive(int number, char* out_buf, size_t max_len) {
    auto c = connection(number);
    const auto text = c.receive();
    if (!text) set_error(ENOTCONN, c.error());
    return copy_text(text.value_or(""), out_buf, max_len);
}
bool ev3_c_net_is_open(int number) { return connection(number).is_open(); }
int ev3_c_net_get_address(int number, char* out_buf, size_t max_len) {
    return copy_text(connection(number).address(), out_buf, max_len);
}
void ev3_c_net_close(int number) {
    connection(number).close();
    std::lock_guard lock(registry());
    connections().erase(number);
}

} // extern "C"
