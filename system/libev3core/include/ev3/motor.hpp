#ifndef EV3_MOTOR_HPP
#define EV3_MOTOR_HPP

#include "device.hpp"
#include <functional>
#include <initializer_list>

namespace ev3 {

/// Motor of the EV3 or NXT. Angles are in degrees, speeds in degrees per second.
///
/// The moves wait for the end unless wait is false. Functions that return bool return false
/// when the motor is not connected, see last_error().
class Motor : public Device {
public:
    explicit Motor(Port port);
    /// With reverse the motor turns the other way.
    Motor(Port port, bool reverse);

    /// Angle since the start or since reset_position().
    int32_t position() const;
    /// Present speed.
    int32_t speed() const;
    /// The fastest speed of this motor. Higher ones are limited to it.
    int32_t max_speed() const;
    /// A movement has not ended yet.
    bool is_running() const;
    /// Something blocks the motor.
    bool is_stalled() const;
    /// The motor keeps its position, see Stop::Hold.
    bool is_holding() const;

    /// Turns until stop() is called.
    bool run(int32_t speed = 360);
    /// Sets the power from -100 to 100 % without a regulation of the speed.
    bool run_direct(int32_t power);
    /// Turns by an angle.
    bool run_angle(int32_t angle, int32_t speed = 360, Stop stop = Stop::Hold, bool wait = true);
    /// Turns to a position.
    bool run_target(int32_t position, int32_t speed = 360, Stop stop = Stop::Hold, bool wait = true);
    /// Turns for some time.
    bool run_time(int32_t time_ms, int32_t speed = 360, Stop stop = Stop::Brake, bool wait = true);
    /// Waits until the motor stops. False when the time is up (0 = no limit).
    bool wait(int32_t timeout_ms = 0) const;

    /// Ends the movement.
    bool stop(Stop stop = Stop::Brake);
    /// Stops and keeps the position.
    bool hold() { return stop(Stop::Hold); }
    /// The present angle becomes the position.
    bool reset_position(int32_t position = 0);
    /// Time to reach the maximum speed and to stop from it. 0 is the default, half a second.
    bool set_ramp(int32_t up_ms, int32_t down_ms);
    /// Changes the direction, see the constructor.
    bool set_reverse(bool reverse);
    /// Stops the motor and sets everything to the state after it was plugged in.
    bool reset();

    /// Calls callback(position) from another thread after every movement.
    void on_stop(std::function<void(int32_t)> callback) const;

    // For the other languages: the number of movements that have ended since the first call.
    // Waits until it differs from seen; a negative seen does not wait. 0 = no limit.
    static int wait_stops(Port port, int seen, int32_t timeout_ms = 0);

private:
    struct StopCounter;

    void opened() const override;
    bool has_state(std::string_view flag) const;
    bool move(const char* command, Stop stop, int32_t speed, size_t target, int32_t value);
    static StopCounter& counter(Port port);
    static void watch(Port port);
    bool command(const char* name) const;

    mutable int32_t max_speed_{0};
    int reverse_{-1}; // -1 = not chosen
};

/// Waits for several motors, e.g. wait_all_stopped({left, right}). False when the time is up
/// (0 = no limit).
bool wait_all_stopped(std::initializer_list<std::reference_wrapper<const Motor>> motors, int32_t timeout_ms = 0);

/// Robot with two driven wheels. Positive angles turn left.
///
/// Distances are in millimetres, speeds in millimetres and degrees per second. The moves wait
/// for the end unless wait is false. When one motor is missing, the other one stops, too.
class DriveBase {
public:
    /// The axle track is the distance of the wheels. The motors must live longer than the robot.
    DriveBase(Motor& left, Motor& right, double wheel_diameter = 56.0, double axle_track = 114.0);
    DriveBase(const DriveBase&) = delete;
    DriveBase& operator=(const DriveBase&) = delete;

    /// Drives until stop() or another move.
    bool drive(double speed, double turn_rate = 0.0);
    /// Drives straight, with a negative distance back.
    bool straight(double distance, double speed = 200.0, Stop stop = Stop::Brake, bool wait = true);
    /// Turns on the spot.
    bool turn(double angle, double turn_rate = 90.0, Stop stop = Stop::Brake, bool wait = true);
    /// Drives a part of a circle that lies left, with a negative radius right.
    bool arc(double radius, double angle, double speed = 200.0, Stop stop = Stop::Brake, bool wait = true);
    /// Stops the robot.
    bool stop(Stop stop = Stop::Brake);
    /// A move has not ended yet.
    bool is_running() const;
    /// Waits for the end of a move. False when the time is up (0 = no limit).
    bool wait(int32_t timeout_ms = 0) const;

    /// Millimetres since reset().
    double distance() const;
    /// Degrees since reset().
    double angle() const;
    /// Sets distance() and angle() to zero.
    void reset();

private:
    bool both(const std::function<bool(Motor&)>& left, const std::function<bool(Motor&)>& right);
    bool move(double left_mm, double right_mm, double seconds, Stop stop, bool wait);
    bool positions(int32_t& left, int32_t& right) const;

    Motor& left_;
    Motor& right_;
    double axle_track_;
    double mm_per_degree_;
    int32_t left_start_{0}, right_start_{0};
};

} // namespace ev3

#endif // EV3_MOTOR_HPP
