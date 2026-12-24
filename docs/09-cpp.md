# 09 — C++

The `libev3core` library is the foundation of all the languages and is also used by the menu. It requires C++20.

## 1. First program

```cpp
#include <ev3/ev3.hpp>

int main() {
    using namespace ev3;
    Display::text(10, 10, "Hello!");
    Display::update();
    Sound::beep();
    Buttons::wait();
}
```

Compiling on a computer and copying to the brick:

```bash
arm-linux-gnueabi-g++ -std=c++20 -O2 -march=armv5te -mfloat-abi=soft \
    -I system/libev3core/include program.cpp -L build/lib -lev3core -o program
scp program root@ev3.local:/home/root/bricked/programs/
```

The menu runs any file that has execute permission.

| Header | Contents |
| :--- | :--- |
| `ev3.hpp` | everything together |
| `motor.hpp` | `Motor`, `DriveBase`, `wait_all_stopped` |
| `sensor.hpp` | `Sensor` and the classes for individual sensors |
| `ui.hpp` | `Buttons`, `Leds`, `Battery`, `Board` |
| `sound.hpp`, `display.hpp` | `Sound`, `Display` |
| `net.hpp` | `Network`, `Wifi`, `Bluetooth`, `Usb`, `Connection` |
| `port.hpp` | `DevicePort` for devices the brick does not recognize |

## 2. Motors

```cpp
#include <cstdio>
#include <ev3/motor.hpp>

int main() {
    using namespace ev3;
    Motor motor(Port::A);
    motor.run_angle(360);                               // one turn, waits until it finishes
    motor.run_time(2000, 300, Stop::Coast, false);      // the program continues
    std::printf("%d\n", motor.position());
    motor.wait(5000);

    Motor left(Port::B), right(Port::C);
    left.run_angle(720, 360, Stop::Hold, false);
    right.run_angle(360, 360, Stop::Hold, false);
    wait_all_stopped({left, right});
}
```

Angles are in degrees, speeds in degrees per second and times in milliseconds. `Stop` determines what the motor does at the target: `Coast` coasts freely to a stop, `Brake` brakes and `Hold` holds the position.

## 3. Robot and sensors

```cpp
#include <ev3/motor.hpp>
#include <ev3/sensor.hpp>

int main() {
    using namespace ev3;
    Motor left(Port::B), right(Port::C);
    DriveBase robot(left, right, 56, 114);              // wheel diameter and distance between wheels in mm
    UltrasonicSensor eyes(Port::S4);

    robot.drive(200);
    while (eyes.is_connected() && eyes.distance() > 150) {}
    robot.stop();
    robot.turn(90);
}
```

The motors must outlive the `DriveBase`. The sensor switches to the required mode on its own, which takes about 0.2 seconds.

## 4. Errors

The library does not throw exceptions. A function returns `false`, zero or an empty `std::optional`, and `last_error()` gives the reason:

```cpp
#include <cstdio>
#include <ev3/motor.hpp>

int main() {
    ev3::Motor motor(ev3::Port::D);
    if (!motor.run_angle(90)) {
        std::printf("%s\n", ev3::last_error().c_str()); // motor D is not connected
        return 1;
    }
}
```

`last_error()` belongs to the thread that called the function. Sound has its own `Sound::last_error()`, the network returns `net::Result` with the error text, and `Connection` has `error()`.

A disconnected motor or sensor works again when you plug it back in.

## 5. Threads and events

All functions can be called from multiple threads. `on_stop` and `on_event` call your function in another thread:

```cpp
#include <ev3/ev3.hpp>
#include <thread>

int main() {
    using namespace ev3;
    Buttons::on_event([](Button, bool pressed) { Leds::set(pressed ? LedColor::Orange : LedColor::Off); });
    std::this_thread::sleep_for(std::chrono::seconds(10));
}
```

## 6. Network and messages

```cpp
#include <cstdio>
#include <ev3/net.hpp>

int main() {
    using namespace ev3;
    for (const auto& network : Wifi::scan()) std::printf("%s %d\n", network.name.c_str(), network.signal);

    Connection other = Network::connect("ev3.local");
    if (!other) return std::printf("%s\n", other.error().c_str()), 1;
    other.send("moving");
    if (const auto answer = other.receive(5000)) std::printf("%s\n", answer->c_str());
}
```

## 7. How fast the library is

- Driver files stay open, so reading a value is a single kernel call.
- Waiting for a motor or a button sleeps in the kernel and does not load the processor.
- Drawing happens in memory, and `Display::update()` sends the finished image.

You can run the core tests on a computer without the brick with `system/libev3core/test/core.sh`.
