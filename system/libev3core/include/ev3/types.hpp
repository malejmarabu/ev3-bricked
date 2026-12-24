#ifndef EV3_TYPES_HPP
#define EV3_TYPES_HPP

#include <chrono>
#include <cstdint>
#include <string>

namespace ev3 {

using Milliseconds = std::chrono::milliseconds;

/// Sockets of the brick: S1 to S4 for sensors, A to D for motors.
enum class Port : uint8_t { S1, S2, S3, S4, A, B, C, D };

/// What a motor does when it has arrived.
enum class Stop : uint8_t {
    Coast, ///< turns freely
    Brake, ///< brakes, but can be turned by hand
    Hold,  ///< keeps the position actively
};

/// Colors of the color sensor.
enum class Color : uint8_t { None, Black, Blue, Green, Yellow, Red, White, Brown };

/// Colors of the lights under the buttons.
enum class LedColor : uint8_t { Off, Green, Red, Orange };

/// Buttons of the brick.
enum class Button : uint8_t { Up, Down, Left, Right, Enter, Back };

/// Why the last call of this thread that works with a motor, a sensor or a port has failed,
/// e.g. "motor B is not connected". Empty after success.
std::string last_error();

} // namespace ev3

#endif // EV3_TYPES_HPP
