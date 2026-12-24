#include "ev3/motor.hpp"
#include "state_watch.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <numbers>
#include <thread>

namespace ev3 {

namespace {

enum : size_t {
    kState, kPosition, kSpeed, kMaxSpeed, kCommand, kStopAction, kSpeedSp, kPositionSp, kTimeSp, kDutySp, kRampUp,
    kRampDown, kPolarity
};

const char* stop_name(Stop stop) {
    switch (stop) {
        case Stop::Coast: return "coast";
        case Stop::Brake: return "brake";
        case Stop::Hold: return "hold";
    }
    return "?"; // from another language, the driver refuses it
}

const char* polarity(bool reverse) { return reverse ? "inversed" : "normal"; }

// The file "state" has flags like "running ramping".
bool contains(const fastio::FileDescriptor& state, std::string_view flag) {
    char buffer[64];
    return state.read_str(buffer, sizeof(buffer)) > 0 && std::string_view(buffer).find(flag) != std::string_view::npos;
}

class Deadline {
public:
    explicit Deadline(int32_t ms) : limited_(ms > 0), end_(Clock::now() + Milliseconds(ms)) {}
    // Time for one sleep, zero when the limit is over
    Milliseconds left() const {
        return limited_ ? std::max(std::chrono::ceil<Milliseconds>(end_ - Clock::now()), Milliseconds(0))
                        : StateWatch::kMaxSleep;
    }
    // The limit for another wait, where 0 would mean no limit
    int32_t rest() const { return limited_ ? static_cast<int32_t>(std::max(left(), Milliseconds(1)).count()) : 0; }

private:
    using Clock = std::chrono::steady_clock;
    bool limited_;
    Clock::time_point end_;
};

} // namespace

Motor::Motor(Port port) : Device("motor", "tacho-motor", port, [] {
    static constexpr Attribute all[] = {
        {"state", O_RDONLY}, {"position", O_RDWR}, {"speed", O_RDONLY}, {"max_speed", O_RDONLY}, {"command", O_WRONLY},
        {"stop_action", O_WRONLY}, {"speed_sp", O_WRONLY}, {"position_sp", O_WRONLY}, {"time_sp", O_WRONLY},
        {"duty_cycle_sp", O_WRONLY}, {"ramp_up_sp", O_WRONLY}, {"ramp_down_sp", O_WRONLY}, {"polarity", O_WRONLY}};
    return std::span<const Attribute>(all);
}()) {
    use([] { return true; }); // opens the files and reports a missing motor
}

Motor::Motor(Port port, bool reverse) : Motor(port) { set_reverse(reverse); }

void Motor::opened() const {
    max_speed_ = number(kMaxSpeed);
    if (reverse_ >= 0) file(kPolarity).write_str(polarity(reverse_)); // plugged in again
}

int32_t Motor::position() const { return use([&] { return number(kPosition); }); }
int32_t Motor::speed() const { return use([&] { return number(kSpeed); }); }
int32_t Motor::max_speed() const { return use([&] { return number(kMaxSpeed); }); }
bool Motor::has_state(std::string_view flag) const { return use([&] { return contains(file(kState), flag); }); }
bool Motor::is_running() const { return has_state("running"); }
bool Motor::is_stalled() const { return has_state("stalled"); }
bool Motor::is_holding() const { return has_state("holding"); }

// ---------------------------------------------------------------- end of a movement

// A thread waits for the end of movements. When the next one starts at once, the thread could
// miss it, so the commands look at the state, too.
struct Motor::StopCounter {
    std::mutex mutex;
    std::condition_variable changed;
    int count{0};
    bool was_running{false};
    std::atomic<bool> started{false};

    void observe(const fastio::FileDescriptor& state) {
        std::lock_guard lock(mutex);
        const bool running = contains(state, "running");
        if (fastio::last_error != 0) return;
        if (was_running && !running) {
            ++count;
            changed.notify_all();
        }
        was_running = running;
    }
};

Motor::StopCounter& Motor::counter(Port port) {
    // Never destroyed: the threads run until the program ends.
    static auto& counters = *new std::array<StopCounter, 4>;
    return counters[static_cast<size_t>(port) - static_cast<size_t>(Port::A)];
}

bool Motor::command(const char* name) const {
    StopCounter* const c = port() >= Port::A && counter(port()).started ? &counter(port()) : nullptr;
    if (c) c->observe(file(kState));
    if (!file(kCommand).write_str(name)) return false;
    if (c) c->observe(file(kState));
    fastio::last_error = 0;
    return true;
}

// ---------------------------------------------------------------- commands

bool Motor::run(int32_t speed) {
    return use([&] {
        // the driver refuses higher speeds
        return file(kSpeedSp).write_int(std::clamp(speed, -max_speed_, max_speed_)) && this->command("run-forever");
    });
}

bool Motor::run_direct(int32_t power) {
    return use([&] {
        return file(kDutySp).write_int(std::clamp(power, -100, 100)) && this->command("run-direct");
    });
}

bool Motor::move(const char* command, Stop stop, int32_t speed, size_t target, int32_t value) {
    return use([&] {
        return file(kStopAction).write_str(stop_name(stop)) &&
               file(kSpeedSp).write_int(std::clamp(speed, -max_speed_, max_speed_)) && file(target).write_int(value) &&
               this->command(command);
    });
}

bool Motor::run_angle(int32_t angle, int32_t speed, Stop stop, bool wait) {
    return move("run-to-rel-pos", stop, speed, kPositionSp, angle) && (!wait || this->wait());
}

bool Motor::run_target(int32_t position, int32_t speed, Stop stop, bool wait) {
    return move("run-to-abs-pos", stop, speed, kPositionSp, position) && (!wait || this->wait());
}

bool Motor::run_time(int32_t time_ms, int32_t speed, Stop stop, bool wait) {
    return move("run-timed", stop, speed, kTimeSp, time_ms) && (!wait || this->wait());
}

bool Motor::stop(Stop stop) {
    return use([&] { return file(kStopAction).write_str(stop_name(stop)) && this->command("stop"); });
}

bool Motor::reset_position(int32_t position) { return use([&] { return file(kPosition).write_int(position); }); }

bool Motor::set_ramp(int32_t up_ms, int32_t down_ms) {
    return use([&] { return file(kRampUp).write_int(up_ms) && file(kRampDown).write_int(down_ms); });
}

bool Motor::set_reverse(bool reverse) {
    return use([&] {
        reverse_ = reverse;
        return file(kPolarity).write_str(polarity(reverse));
    });
}

bool Motor::reset() {
    return use([&] {
        reverse_ = -1;
        return this->command("reset");
    });
}

bool Motor::wait(int32_t timeout_ms) const {
    const Deadline deadline(timeout_ms);
    StateWatch watch;
    if (!use([&] { return watch.open(file(kState)); })) return false;
    while (contains(watch.attribute(), "running")) {
        const auto left = deadline.left();
        if (left.count() == 0) return false;
        watch.wait(left);
    }
    return fastio::last_error == 0 || use([&] { // unplugged meanwhile
        fastio::last_error = ENODEV;
        return false;
    });
}

bool wait_all_stopped(std::initializer_list<std::reference_wrapper<const Motor>> motors, int32_t timeout_ms) {
    const Deadline deadline(timeout_ms);
    return std::all_of(motors.begin(), motors.end(), [&](const Motor& m) { return m.wait(deadline.rest()); });
}

// ---------------------------------------------------------------- callbacks

void Motor::watch(Port port) {
    StopCounter& c = counter(port);
    for (const Motor motor(port);; std::this_thread::sleep_for(Milliseconds(500))) {
        StateWatch state;
        if (!motor.use([&] { return state.open(motor.file(kState)); })) continue;
        for (;;) {
            c.observe(state.attribute());
            if (fastio::last_error != 0) break; // unplugged
            state.wait(StateWatch::kMaxSleep);
        }
    }
}

int Motor::wait_stops(Port port, int seen, int32_t timeout_ms) {
    if (port < Port::A || port > Port::D) return 0;
    StopCounter& c = counter(port);
    std::unique_lock lock(c.mutex);
    if (!c.started.exchange(true)) std::thread(watch, port).detach();
    const auto changed = [&] { return c.count != seen; };
    if (seen < 0) return c.count;
    if (timeout_ms > 0) c.changed.wait_for(lock, Milliseconds(timeout_ms), changed);
    else c.changed.wait(lock, changed);
    return c.count;
}

void Motor::on_stop(std::function<void(int32_t)> callback) const {
    std::thread([port = port(), seen = wait_stops(port(), -1), callback = std::move(callback)]() mutable {
        for (const Motor motor(port);; ++seen) {
            wait_stops(port, seen);
            callback(motor.position());
        }
    }).detach();
}

// ---------------------------------------------------------------- DriveBase

namespace {

constexpr double kRampMs = 500.0;

double to_radians(double degrees) { return degrees * std::numbers::pi / 180.0; }

// Defined for every number. The motor limits the speed anyway.
int32_t to_int(double v) { return static_cast<int32_t>(std::lround(std::clamp(v, -1e9, 1e9))); }

bool refuse() {
    detail::error() = {EINVAL, "", -1, "the sizes and the speed of a robot must be greater than zero"};
    return false;
}

} // namespace

DriveBase::DriveBase(Motor& left, Motor& right, double wheel_diameter, double axle_track)
    : left_(left), right_(right), axle_track_(axle_track), mm_per_degree_(std::numbers::pi * wheel_diameter / 360.0) {
    reset();
}

// A robot with one working wheel would turn round and round, so both start or none.
bool DriveBase::both(const std::function<bool(Motor&)>& left, const std::function<bool(Motor&)>& right) {
    if (!(mm_per_degree_ > 0.0) || !(axle_track_ > 0.0)) return refuse();
    const bool left_ok = left(left_);
    if (left_ok && right(right_)) return true;
    const detail::Error error = detail::error();
    (left_ok ? left_ : right_).stop();
    detail::error() = error;
    return false;
}

bool DriveBase::drive(double speed, double turn_rate) {
    if (!std::isfinite(speed) || !std::isfinite(turn_rate)) return refuse();
    const double turn = to_radians(turn_rate) * axle_track_ / 2.0;
    return both([&](Motor& m) { return m.run(to_int((speed - turn) / mm_per_degree_)); },
                [&](Motor& m) { return m.run(to_int((speed + turn) / mm_per_degree_)); });
}

// Moves both wheels so that they arrive at the same time.
bool DriveBase::move(double left_mm, double right_mm, double seconds, Stop stop, bool wait) {
    if (!std::isfinite(seconds) || !std::isfinite(left_mm) || !std::isfinite(right_mm)) return refuse();
    const double faster = std::max(std::abs(left_mm), std::abs(right_mm));
    const auto start = [&](Motor& motor, double mm) {
        const int32_t degrees = to_int(mm / mm_per_degree_);
        if (degrees == 0) return motor.stop(Stop::Hold);
        // The slower wheel accelerates less, so both need the same time and the robot
        // does not leave the curve when it starts and stops.
        const int32_t ramp = to_int(std::min(kRampMs * faster / std::abs(mm), 20000.0));
        const int32_t speed = to_int(std::abs(mm) / mm_per_degree_ / seconds);
        return motor.set_ramp(ramp, ramp) && motor.run_angle(degrees, std::max(speed, 1), stop, false) &&
               motor.set_ramp(0, 0); // for the next commands
    };
    return both([&](Motor& m) { return start(m, left_mm); }, [&](Motor& m) { return start(m, right_mm); }) &&
           (!wait || this->wait());
}

bool DriveBase::straight(double distance, double speed, Stop stop, bool wait) {
    if (!(speed > 0.0)) return refuse();
    return move(distance, distance, std::abs(distance) / speed, stop, wait);
}

bool DriveBase::turn(double angle, double turn_rate, Stop stop, bool wait) {
    if (!(turn_rate > 0.0)) return refuse();
    const double mm = to_radians(angle) * axle_track_ / 2.0;
    return move(-mm, mm, std::abs(angle) / turn_rate, stop, wait);
}

bool DriveBase::arc(double radius, double angle, double speed, Stop stop, bool wait) {
    if (!(speed > 0.0)) return refuse();
    const double half = axle_track_ / 2.0, r = std::abs(radius), turn = to_radians(angle);
    // the faster wheel does not exceed the speed on a tight curve
    const double seconds = std::abs(turn) * std::max(r, half) / speed;
    const double inner = turn * (r - half), outer = turn * (r + half);
    return radius < 0 ? move(outer, inner, seconds, stop, wait) : move(inner, outer, seconds, stop, wait);
}

bool DriveBase::stop(Stop stop) {
    const bool left = left_.stop(stop);
    const detail::Error error = detail::error();
    const bool right = right_.stop(stop);
    if (!left) detail::error() = error;
    return left && right;
}

bool DriveBase::is_running() const {
    return left_.is_running() || (detail::error().code == 0 && right_.is_running());
}

bool DriveBase::wait(int32_t timeout_ms) const { return wait_all_stopped({left_, right_}, timeout_ms); }

bool DriveBase::positions(int32_t& left, int32_t& right) const {
    left = left_.position();
    if (detail::error().code != 0) return false;
    right = right_.position();
    return detail::error().code == 0;
}

void DriveBase::reset() {
    int32_t left, right;
    if (!positions(left, right)) return;
    left_start_ = left;
    right_start_ = right;
}

double DriveBase::distance() const {
    int32_t left, right;
    if (!positions(left, right)) return 0.0;
    return (static_cast<double>(left) - left_start_ + right - right_start_) / 2.0 * mm_per_degree_;
}

double DriveBase::angle() const {
    int32_t left, right;
    if (!positions(left, right)) return 0.0;
    const double mm = (static_cast<double>(right) - right_start_ - left + left_start_) * mm_per_degree_;
    return mm / axle_track_ * (180.0 / std::numbers::pi);
}

} // namespace ev3
