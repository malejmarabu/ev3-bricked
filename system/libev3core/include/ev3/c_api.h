#ifndef EV3_C_API_H
#define EV3_C_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The bindings for Python, MicroPython and Java are generated from this header
// by bindings/generate.py. It understands:
//   char* out_buf, size_t max_len       a text that is returned
//   int32_t* out_*, size_t max_count    numbers that are returned
//   int32_t* name                       one number that is returned
//   EV3_BLOCKING                        may take long, other threads run meanwhile
// Functions with other pointers are only for C.
#define EV3_BLOCKING

// Ports are 0 to 3 for the sensors S1 to S4 and 4 to 7 for the motors A to D.
// Angles are in degrees, speeds in degrees per second, times in milliseconds. A timeout of
// 0 means no limit. Functions that write a text to out_buf return its length.

// ---------------------------------------------------------------- errors

/// Error of the last call in this thread that works with a port, a drive or the network: a
/// number like errno, 0 after success.
int ev3_c_error(void);
/// The same as a text, e.g. "motor B is not connected". Empty after success.
int ev3_c_last_error(char* out_buf, size_t max_len);

// ---------------------------------------------------------------- motors

/// False when nothing is connected.
bool ev3_c_motor_connected(int port);
/// Name of the driver, e.g. "lego-ev3-l-motor".
int ev3_c_motor_get_name(int port, char* out_buf, size_t max_len);
/// Angle since the start or since ev3_c_motor_reset_position().
int32_t ev3_c_motor_get_position(int port);
/// Present speed.
int32_t ev3_c_motor_get_speed(int port);
/// The fastest speed of this motor.
int32_t ev3_c_motor_get_max_speed(int port);
/// A movement has not ended yet.
bool ev3_c_motor_is_running(int port);
/// Something blocks the motor.
bool ev3_c_motor_is_stalled(int port);
/// The motor keeps its position.
bool ev3_c_motor_is_holding(int port);
/// With true the motor turns the other way.
bool ev3_c_motor_set_reverse(int port, bool reverse);
/// Time to reach the maximum speed and to stop from it. 0 is the default.
bool ev3_c_motor_set_ramp(int port, int32_t up_ms, int32_t down_ms);
/// Turns until ev3_c_motor_stop() is called.
bool ev3_c_motor_run(int port, int32_t speed);
/// Sets the power from -100 to 100 % without a regulation of the speed.
bool ev3_c_motor_run_direct(int port, int32_t power);
/// Starts to turn by an angle. The stop action is 0 coast, 1 brake, 2 hold.
bool ev3_c_motor_run_angle(int port, int32_t angle, int32_t speed, int stop_action);
/// Starts to turn to a position.
bool ev3_c_motor_run_target(int port, int32_t position, int32_t speed, int stop_action);
/// Starts to turn for some time.
bool ev3_c_motor_run_time(int port, int32_t time_ms, int32_t speed, int stop_action);
/// Ends the movement.
bool ev3_c_motor_stop(int port, int stop_action);
/// The present angle becomes the position.
bool ev3_c_motor_reset_position(int port, int32_t position);
/// Waits until the motor stops. False when the time is up.
EV3_BLOCKING bool ev3_c_motor_wait(int port, int32_t timeout_ms);
/// The same for more motors: bit 0 is motor A, bit 3 is motor D.
EV3_BLOCKING bool ev3_c_motor_wait_all(int motors, int32_t timeout_ms);
/// Number of movements that have ended. Waits until it differs from seen, with a negative
/// seen it returns at once.
EV3_BLOCKING int ev3_c_motor_wait_stops(int port, int seen, int32_t timeout_ms);

// ---------------------------------------------------------------- sensors

/// False when nothing is connected.
bool ev3_c_sensor_connected(int port);
/// Waits for a sensor that is plugged in but not ready yet. False when there is none.
EV3_BLOCKING bool ev3_c_sensor_open(int port, int32_t timeout_ms);
/// Name of the driver, e.g. "lego-ev3-color".
int ev3_c_sensor_get_name(int port, char* out_buf, size_t max_len);
/// Name of the mode, e.g. "COL-REFLECT".
int ev3_c_sensor_get_mode(int port, char* out_buf, size_t max_len);
/// Switches to a mode.
EV3_BLOCKING bool ev3_c_sensor_set_mode(int port, const char* name);
/// Names of all modes, separated by spaces.
int ev3_c_sensor_get_modes(int port, char* out_buf, size_t max_len);
/// Sends a command of the driver, e.g. a calibration.
bool ev3_c_sensor_command(int port, const char* name);
/// Unit of the values, e.g. "cm", empty when there is none.
int ev3_c_sensor_get_units(int port, char* out_buf, size_t max_len);
/// One value of the mode as a whole number.
int32_t ev3_c_sensor_get_value(int port, int index);
/// One value with its decimal places.
float ev3_c_sensor_get_float_value(int port, int index);
/// All values of the mode, returns their number.
size_t ev3_c_sensor_get_values(int port, int32_t* out_values, size_t max_count);
/// 0 none, 1 touch, 2 color, 3 ultrasonic, 4 gyro, 5 infrared, 6 NXT light, 7 NXT sound, 99 other
int ev3_c_sensor_detect_type(int port);

// Every reading switches the sensor to the mode that it needs.

/// Is the touch sensor pressed?
bool ev3_c_touch_is_pressed(int port);
/// 0 none, 1 black, 2 blue, 3 green, 4 yellow, 5 red, 6 white, 7 brown
EV3_BLOCKING int ev3_c_color_get_color(int port);
/// Reflected light, 0 to 100 %.
EV3_BLOCKING int32_t ev3_c_color_get_reflected(int port);
/// Light of the surroundings, 0 to 100 %.
EV3_BLOCKING int32_t ev3_c_color_get_ambient(int port);
/// Red, green and blue, 0 to 1020.
EV3_BLOCKING bool ev3_c_color_get_rgb(int port, int32_t* red, int32_t* green, int32_t* blue);
/// Millimetres, 2550 if there is nothing.
EV3_BLOCKING int32_t ev3_c_ultrasonic_get_distance(int port);
/// Is another ultrasonic sensor working near?
EV3_BLOCKING bool ev3_c_ultrasonic_is_other_sensor_present(int port);
/// Degrees since ev3_c_gyro_reset().
EV3_BLOCKING int32_t ev3_c_gyro_get_angle(int port);
/// Degrees per second.
EV3_BLOCKING int32_t ev3_c_gyro_get_rate(int port);
/// Sets the angle to zero. The robot must not move.
EV3_BLOCKING bool ev3_c_gyro_reset(int port);
/// Distance of an obstacle, 0 to 100 %.
EV3_BLOCKING int32_t ev3_c_infrared_get_proximity(int port);
/// Heading from -25 to 25 and distance from 0 to 100. False if the beacon is not seen.
/// Channels are 1 to 4.
EV3_BLOCKING bool ev3_c_infrared_get_beacon(int port, int channel, int32_t* heading, int32_t* distance);
/// Pressed button of the remote control, 0 = none.
EV3_BLOCKING int ev3_c_infrared_get_button(int port, int channel);
/// Light sensor of the NXT, reflected light in %.
EV3_BLOCKING float ev3_c_light_get_reflected(int port);
/// Light sensor of the NXT, light of the surroundings in %.
EV3_BLOCKING float ev3_c_light_get_ambient(int port);
/// Sound sensor of the NXT, loudness in %.
EV3_BLOCKING float ev3_c_loudness_get_level(int port);

// ---------------------------------------------------------------- sockets

/// What is plugged in, e.g. "ev3-uart" or "no-sensor".
int ev3_c_port_get_status(int port, char* out_buf, size_t max_len);
/// Type of the connection, usually "auto".
int ev3_c_port_get_mode(int port, char* out_buf, size_t max_len);
/// Changes the type of the connection.
bool ev3_c_port_set_mode(int port, const char* name);

// ---------------------------------------------------------------- robot with two driven wheels
// Positive angles turn left. Sizes are in millimetres, speeds in millimetres per second.
// The moves only start, ev3_c_drive_wait() waits for the end.

/// Returns the number for the other functions, -1 if a motor is not connected.
int ev3_c_drive_create(int left_port, int right_port, double wheel_diameter, double axle_track);
/// Drives until ev3_c_drive_stop() or another move.
bool ev3_c_drive_run(int drive, double speed, double turn_rate);
/// Drives straight.
bool ev3_c_drive_straight(int drive, double distance, double speed, int stop_action);
/// Turns on the spot.
bool ev3_c_drive_turn(int drive, double angle, double turn_rate, int stop_action);
/// Drives a part of a circle that lies left, with a negative radius right.
bool ev3_c_drive_arc(int drive, double radius, double angle, double speed, int stop_action);
/// Stops the robot.
bool ev3_c_drive_stop(int drive, int stop_action);
/// A move has not ended yet.
bool ev3_c_drive_is_running(int drive);
/// Waits for the end of a move. False when the time is up.
EV3_BLOCKING bool ev3_c_drive_wait(int drive, int32_t timeout_ms);
/// Millimetres since ev3_c_drive_reset().
double ev3_c_drive_get_distance(int drive);
/// Degrees since ev3_c_drive_reset().
double ev3_c_drive_get_angle(int drive);
/// Sets the distance and the angle to zero.
void ev3_c_drive_reset(int drive);

// ---------------------------------------------------------------- lights, buttons, battery

/// 0 off, 1 green, 2 red, 3 orange
void ev3_c_led_set(int left, int right);
/// The system controls the lights, e.g. "heartbeat". "none" ends it.
void ev3_c_led_set_trigger(const char* name);

/// The pressed buttons as bits: 0 up, 1 down, 2 left, 3 right, 4 enter, 5 back.
int ev3_c_button_get_pressed(void);
/// Waits for the next press. Returns the button, -1 when the time is up.
EV3_BLOCKING int ev3_c_button_wait(int32_t timeout_ms);
/// Waits for the next press or release: the button, plus 16 for a press, or -1. A thread
/// gets all events since its first call.
EV3_BLOCKING int ev3_c_button_wait_event(int32_t timeout_ms);

/// Voltage in millivolts.
int32_t ev3_c_battery_get_voltage_mv(void);
/// Current in milliamperes.
int32_t ev3_c_battery_get_current_ma(void);
/// Charge, 0 to 100 %.
int32_t ev3_c_battery_get_percentage(void);
/// Is it the rechargeable battery of LEGO?
bool ev3_c_battery_is_rechargeable(void);
/// Revision of the hardware.
int ev3_c_board_hw_rev(char* out_buf, size_t max_len);
/// Serial number of the brick.
int ev3_c_board_serial_num(char* out_buf, size_t max_len);

// ---------------------------------------------------------------- sound

/// Short tones.
EV3_BLOCKING void ev3_c_sound_beep(int count);
/// One tone, the frequency 0 is a pause. A negative volume is the one from the settings.
EV3_BLOCKING void ev3_c_sound_play_tone(int32_t frequency_hz, int32_t time_ms, int32_t volume);
/// The same in the background.
void ev3_c_sound_start_tone(int32_t frequency_hz, int32_t time_ms, int32_t volume);
/// Plays a WAV or RSF file. False if it cannot be played or if it was stopped.
EV3_BLOCKING bool ev3_c_sound_play_file(const char* path);
/// The same in the background. False if the file cannot be played.
bool ev3_c_sound_start_file(const char* path);
/// A sound is playing.
bool ev3_c_sound_is_playing(void);
/// Waits for the end of the sound. False when the time is up.
EV3_BLOCKING bool ev3_c_sound_wait(int32_t timeout_ms);
/// Ends the sound immediately.
void ev3_c_sound_stop(void);
/// Why the last file could not be played, empty after success.
int ev3_c_sound_last_error(char* out_buf, size_t max_len);
/// Volume from the settings, 0 to 100 %.
int32_t ev3_c_sound_get_volume(void);
/// Changes the volume, 0 to 100 %.
void ev3_c_sound_set_volume(int32_t percent);

// ---------------------------------------------------------------- display
// 178 x 128 pixels. Drawings appear after ev3_c_display_update().

/// False when the display cannot be used.
bool ev3_c_display_is_available(void);
/// Erases the drawing.
void ev3_c_display_clear(void);
/// Shows the drawing.
void ev3_c_display_update(void);
/// Text, a character has 8 x 8 pixels.
void ev3_c_display_text(int x, int y, const char* text, bool invert);
/// One point.
void ev3_c_display_pixel(int x, int y, bool black);
/// Line between two points.
void ev3_c_display_line(int x0, int y0, int x1, int y1, bool black);
/// Rectangle with its upper left corner at x, y.
void ev3_c_display_rect(int x, int y, int width, int height, bool fill, bool black);
/// Circle around the point x, y.
void ev3_c_display_circle(int x, int y, int radius, bool fill, bool black);
/// Picture with one bit for a pixel, the lowest bit is left. Rows start at a new byte.
void ev3_c_display_bitmap(int x, int y, int width, int height, const uint8_t* data);
/// Shows rows of another picture with 24 bytes for a row.
void ev3_c_display_show(const uint8_t* picture, int first_row, int last_row);

// ---------------------------------------------------------------- network

/// Sends a request to the network service. The request and the answer are the same as of
/// the command "ev3net". Words are separated by tabs, e.g. "wifi\tconnect\tHome\tpassword",
/// lines of the answer by \n. Returns the length of the answer or -1.
EV3_BLOCKING int ev3_c_net_call(const char* request, char* out_buf, size_t max_len);

// Text messages between bricks and computers, one line for each. The functions that open a
// connection return its number or -1.

/// Connects to a program on a brick or a computer.
EV3_BLOCKING int ev3_c_net_connect(const char* host, int port, int32_t timeout_ms);
/// Waits until somebody connects. Returns -1 without an error when the time is up.
EV3_BLOCKING int ev3_c_net_accept(int port, int32_t timeout_ms);
/// Opens the serial port of the connected Bluetooth device.
int ev3_c_net_open_serial(void);
/// Sends a message of one line.
EV3_BLOCKING bool ev3_c_net_send(int connection, const char* text);
/// Waits for a message. False when the time is up. After true ev3_c_net_receive() does not
/// wait; it fails if the connection has ended.
EV3_BLOCKING bool ev3_c_net_wait(int connection, int32_t timeout_ms);
/// The next message.
EV3_BLOCKING int ev3_c_net_receive(int connection, char* out_buf, size_t max_len);
/// False when the connection has ended.
bool ev3_c_net_is_open(int connection);
/// Address of the other side.
int ev3_c_net_get_address(int connection, char* out_buf, size_t max_len);
/// Ends the connection.
void ev3_c_net_close(int connection);

#ifdef __cplusplus
}
#endif

#endif // EV3_C_API_H
