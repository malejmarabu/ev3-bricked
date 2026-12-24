#include "ev3/sensor.hpp"
#include "ev3/port.hpp"

#include <algorithm>
#include <thread>

namespace ev3 {

namespace {

enum : size_t { kMode, kModes, kCommand, kDecimals, kUnits, kCount, kValue };
constexpr int kValues = 8;

std::vector<std::string> words(const std::string& text) {
    std::vector<std::string> out;
    for (size_t at = 0; (at = text.find_first_not_of(' ', at)) != std::string::npos;) {
        const size_t end = std::min(text.find(' ', at), text.size());
        out.push_back(text.substr(at, end - at));
        at = end;
    }
    return out;
}

} // namespace

Sensor::Sensor(Port port, Milliseconds wait) : Device("sensor", "lego-sensor", port, [] {
    static constexpr Attribute all[] = {
        {"mode", O_RDWR}, {"modes", O_RDONLY}, {"command", O_WRONLY}, {"decimals", O_RDONLY}, {"units", O_RDONLY},
        {"num_values", O_RDONLY}, {"value0", O_RDONLY}, {"value1", O_RDONLY}, {"value2", O_RDONLY}, {"value3", O_RDONLY},
        {"value4", O_RDONLY}, {"value5", O_RDONLY}, {"value6", O_RDONLY}, {"value7", O_RDONLY}};
    return std::span<const Attribute>(all);
}()) {
    if (is_connected()) return;
    // The socket notices a sensor earlier than its driver can use it.
    const auto end = std::chrono::steady_clock::now() + wait;
    for (const DevicePort socket(port); std::chrono::steady_clock::now() < end;) {
        const std::string status = socket.status();
        if (status.empty() || status == "no-sensor" || status == "error") break;
        std::this_thread::sleep_for(Milliseconds(50));
        if (is_connected()) return;
    }
    use([] { return true; }); // reports the missing sensor
}

std::string Sensor::mode() const { return use([&] { return text(kMode); }); }
std::vector<std::string> Sensor::modes() const { return words(use([&] { return text(kModes); })); }
bool Sensor::set_mode(std::string_view name) { return use([&] { return file(kMode).write_str(name); }); }
bool Sensor::command(std::string_view name) { return use([&] { return file(kCommand).write_str(name); }); }
std::string Sensor::units() const { return use([&] { return text(kUnits); }); }

bool Sensor::select(std::string_view mode) const {
    char current[32];
    if (file(kMode).read_str(current, sizeof(current)) > 0 && mode == current) return true;
    // The driver returns from this write once data in the new mode has arrived.
    return file(kMode).write_str(mode);
}

int32_t Sensor::raw(int index) const noexcept {
    if (index >= 0 && index < kValues) return number(kValue + static_cast<size_t>(index));
    fastio::last_error = EINVAL;
    return 0;
}

float Sensor::scaled(int index) const noexcept {
    static constexpr float divisors[] = {1.0f, 10.0f, 100.0f, 1000.0f, 10000.0f};
    const int32_t decimals = number(kDecimals); // the error of the value is more important
    return static_cast<float>(raw(index)) / divisors[std::clamp(decimals, 0, 4)];
}

int32_t Sensor::value(int index) const { return use([&] { return raw(index); }); }
float Sensor::float_value(int index) const { return use([&] { return scaled(index); }); }
int32_t Sensor::value_in(std::string_view mode, int index) const { return in_mode(mode, [&] { return raw(index); }); }
float Sensor::float_in(std::string_view mode) const { return in_mode(mode, [&] { return scaled(0); }); }

std::vector<int32_t> Sensor::values() const {
    return use([&] {
        std::vector<int32_t> all;
        const int count = std::min(number(kCount), kValues);
        for (int i = 0; i < count && fastio::last_error == 0; ++i) all.push_back(raw(i));
        if (fastio::last_error != 0) all.clear();
        return all;
    });
}

// ---------------------------------------------------------------- EV3

bool TouchSensor::is_pressed() const { return value() == 1; }

Color ColorSensor::color() const {
    const int32_t id = value_in("COL-COLOR");
    return id >= 0 && id <= static_cast<int32_t>(Color::Brown) ? static_cast<Color>(id) : Color::None;
}
int32_t ColorSensor::reflected() const { return value_in("COL-REFLECT"); }
int32_t ColorSensor::ambient() const { return value_in("COL-AMBIENT"); }
ColorSensor::Rgb ColorSensor::rgb() const {
    return in_mode("RGB-RAW", [&] { return Rgb{raw(0), raw(1), raw(2)}; });
}

int32_t UltrasonicSensor::distance() const {
    // The EV3 sensor measures tenths of a centimetre, the NXT one whole centimetres.
    return in_mode("US-DIST-CM", [&] { return static_cast<int32_t>(scaled(0) * 10.0f + 0.5f); });
}
bool UltrasonicSensor::is_other_sensor_present() const { return value_in("US-LISTEN") != 0; }

// GYRO-G&A measures both: value0 is the angle and value1 the rate. It is selected
// only when the rate is wanted for the first time, because the angle can start
// from zero again after a change of the mode.
int32_t GyroSensor::angle() const {
    return use([&] {
        char current[32];
        const bool has_angle = file(kMode).read_str(current, sizeof(current)) > 0 && std::string_view(current) == "GYRO-ANG";
        return has_angle || select("GYRO-G&A") ? raw(0) : 0;
    });
}
int32_t GyroSensor::rate() const { return value_in("GYRO-G&A", 1); }
bool GyroSensor::reset() {
    return use([&] { return file(kMode).write_str("GYRO-RATE") && file(kMode).write_str("GYRO-ANG"); });
}

int32_t InfraredSensor::proximity() const { return value_in("IR-PROX"); }

std::optional<InfraredSensor::Beacon> InfraredSensor::beacon(int channel) const {
    return in_mode("IR-SEEK", [&]() -> std::optional<Beacon> {
        if (channel < 1 || channel > 4) channel = 0; // an impossible value
        const Beacon b{raw(channel * 2 - 2), raw(channel * 2 - 1)};
        if (fastio::last_error != 0 || b.distance < 0) return std::nullopt; // -128 without a beacon
        return b;
    });
}
int32_t InfraredSensor::button(int channel) const {
    return value_in("IR-REMOTE", channel >= 1 && channel <= 4 ? channel - 1 : -1);
}

// ---------------------------------------------------------------- NXT

float LightSensor::reflected() const { return float_in("REFLECT"); }
float LightSensor::ambient() const { return float_in("AMBIENT"); }
float SoundSensor::level() const { return float_in("DB"); }

// ---------------------------------------------------------------- sockets

DevicePort::DevicePort(Port port) : Device("port", "lego-port", port, [] {
    static constexpr Attribute all[] = {{"mode", O_RDWR}, {"modes", O_RDONLY}, {"status", O_RDONLY}, {"set_device", O_WRONLY}};
    return std::span<const Attribute>(all);
}()) {}

std::string DevicePort::mode() const { return use([&] { return text(0); }); }
std::vector<std::string> DevicePort::modes() const { return words(use([&] { return text(1); })); }
std::string DevicePort::status() const { return use([&] { return text(2); }); }
bool DevicePort::set_mode(std::string_view name) { return use([&] { return file(0).write_str(name); }); }
bool DevicePort::set_device(std::string_view name) { return use([&] { return file(3).write_str(name); }); }

} // namespace ev3
