# 06 — Programming the brick: C++, Python, MicroPython and Java

All languages use the same library `libev3core`. Motors, sensors, sound and the network therefore behave the same everywhere, and one fix applies to all of them.

```
  program in C++   Python        MicroPython     Java (dev.bricked.*)
       │           ev3core.py    ev3core.py      bricked.jar
       │              │ _ev3.so     │ _ev3.py (ffi)  │ libev3native.so (JNI)
       │              └──────┬──────┘                │
       │                     ▼                       │
       │          C ABI (ev3/c_api.h) ◄──────────────┘
       ▼                     │
  libev3core.so  ◄───────────┘        ev3menu and ev3ctl use it directly
       │
       ├── kernel drivers (motors, sensors, display, buttons, LEDs, sound)
       └── ev3netd (Wi-Fi, Bluetooth, USB)
```

What is the same in all languages:

- Angles are in degrees, speeds in degrees per second, times in milliseconds. Distances are in millimetres.
- When a motor or sensor is missing, the error says on which port. Once it is plugged in, it works again.
- Functions can be called from several threads.
- When a program ends, the menu stops the motors, the sound and any processes that the program left running.
- The kernel driver and the PRU regulate the motors, not the program: the driver plans the movement and the PRU corrects the power 1000 times per second. A slower language therefore does not drive any worse, see [chapter 4](#4-motor-regulation).

---

## 1. Language documentation

| Language | Guide with examples | Reference of all classes |
| :--- | :--- | :--- |
| Python, MicroPython | [07 — Python](./07-python.md) | `output/docs/python/index.html` |
| Java | [08 — Java](./08-java.md) | `output/docs/java/index.html` (Javadoc) |
| C++ | [09 — C++](./09-cpp.md) | `output/docs/cpp/index.html` |
| C and other languages | [10 — C](./10-c.md) | `output/docs/c/index.html` |

The reference is built from the comments in the code by the `make docs` command. The starting page is `output/docs/index.html`. If a public function has no description, the command ends with an error.

---

## 2. Common API

All languages have the same classes and the same methods. They differ only in the notation that is usual in the given language:

| | C++ | Python, MicroPython | Java |
| :--- | :--- | :--- | :--- |
| Start of a program | `#include <ev3/ev3.hpp>` | `from ev3core import *` | `import dev.bricked.*;` |
| Method | `motor.run_angle(360)` | `motor.run_angle(360)` | `motor.runAngle(360)` |
| Value | `sensor.distance()` | `sensor.distance` | `sensor.getDistance()` |
| Changing a value | `sensor.set_mode("…")` | `sensor.mode = "…"` | `sensor.setMode("…")` |
| Waiting | `motor.wait()` | `motor.wait()` | `motor.await()` |
| Constant | `Stop::Hold` | `Stop.HOLD` | `Stop.HOLD` |
| Nothing (timed out) | an empty `std::optional` | `None` | `null` |
| Error | return value | `OSError` | `DeviceException` |

In Java it is `await`, because every object already has a `wait` method.

| Class | What it can do (Python syntax) |
| :--- | :--- |
| `Motor` | `position`, `speed`, `max_speed`, `name`, `is_running`, `is_stalled`, `is_holding`, `run`, `run_direct`, `run_angle`, `run_target`, `run_time`, `wait`, `stop`, `hold`, `reset_position`, `set_ramp`, `on_stop` |
| `DriveBase` | `drive`, `straight`, `turn`, `arc`, `wait`, `stop`, `distance`, `angle`, `reset` |
| `Sensor` | `name`, `mode`, `modes`, `value`, `values`, `float_value`, `units`, `command` for any sensor |
| `TouchSensor`, `ColorSensor`, `UltrasonicSensor` | `is_pressed`; `color`, `reflected`, `ambient`, `rgb`; `distance` |
| `GyroSensor`, `InfraredSensor` | `angle`, `rate`, `reset`; `proximity`, `beacon`, `button` |
| `LightSensor`, `SoundSensor` (NXT) | `reflected`, `ambient`; `level` |
| `Buttons`, `Leds`, `Sound`, `Display`, `Battery` | buttons, lights, sound, display and battery |
| `Network` | `address`, `name`, `set_name`, `use_dhcp`, `set_address`, `status`, `connect`, `accept` |
| `Wifi` | `scan`, `connect`, `disconnect`, `forget`, `network`, `address`, `set_enabled` |
| `Bluetooth` | `scan`, `devices`, `pair`, `pairing_request`, `answer`, `connect`, `disconnect`, `forget`, `open_serial`, `name`, `set_name`, `set_visible`, `set_enabled` |
| `Usb` | `mode`, `set_mode`, `is_connected` |
| `Connection` | `send`, `receive`, `wait`, `close`, `address`: messages between bricks and the computer, see [chapter 04](./04-network-bluetooth-and-usb.md#61-messages-between-bricks-and-a-computer) |

The same program in all languages:

```cpp
#include <ev3/ev3.hpp>
using namespace ev3;

int main() {
    Motor left(Port::B), right(Port::C);
    DriveBase robot(left, right, 56, 114);
    UltrasonicSensor eyes(Port::S4);
    robot.drive(200, 0);
    while (eyes.distance() > 150) {}
    robot.stop();
}
```

```python
from ev3core import *

robot = DriveBase(Motor(Port.B), Motor(Port.C), 56, 114)
eyes = UltrasonicSensor(Port.S4)
robot.drive(200)
while eyes.distance > 150:
    pass
robot.stop()
```

```java
import dev.bricked.*;

public class Drive {
    public static void main(String[] args) {
        DriveBase robot = new DriveBase(new Motor(Port.B), new Motor(Port.C), 56, 114);
        UltrasonicSensor eyes = new UltrasonicSensor(Port.S4);
        robot.drive(200);
        while (eyes.getDistance() > 150) {}
        robot.stop();
    }
}
```

The list of all names is in `system/libev3core/bindings/api.txt`. The program `system/libev3core/test/api.py <bricked.jar>` checks that all languages have them. How to add a new function is described in the [C guide](./10-c.md#4-connecting-another-language).

---

## 3. The `ev3ctl` command

Control and monitoring from the command line:

```sh
ev3ctl battery
ev3ctl motor A angle 360 500
ev3ctl motor A stop
ev3ctl sensor 1
ev3ctl sensor 1 mode COL-REFLECT
ev3ctl play /home/root/hello.wav
```

With `--json` it prints the state for scripts. `ev3ctl` with no parameters shows all commands.

---

## 4. Motor regulation

The driver (`motors/tacho_motor_regulator.c`) computes a plan for every movement: where the motor should be at each moment and how fast it should turn. The motor speeds up and slows down smoothly and ends exactly at the target. The power is mostly computed from the plan; the measured position and speed only correct it. The Linux driver computes the plan 100 times per second and sends the power that the movement needs; the PRU corrects that power 1000 times per second and writes it to the PWM.

- A new movement continues at the speed of the previous one, without a jerk.
- When the motor cannot keep up (weak battery, heavy load), the plan waits for it. The motor then does not try to catch up.
- The default ramp from zero to full speed takes 0.5 s. It is changed by `set_ramp(up_ms, down_ms)`, in Java `setRamp`.
- `DriveBase` ramps both wheels proportionally in a turn, so the robot keeps its arc even while accelerating.

The constants are in `motors/ev3_motor_defs.c`. They were found by the program `test/regulator.c`, which runs the same regulation on a computer with a model of the motor and prints how far the motor overshoots and how the power fluctuates at a constant speed:

```bash
cd drivers/lego-linux-drivers && gcc -O2 -Iinclude test/regulator.c -lm -o /tmp/regulator && /tmp/regulator
```

The medium motor has gentler constants than the large one. Its rotor is so light that it responds sooner than its speed is measured (the measurement takes at least 20 ms); with stronger regulation it oscillates and jerks. The constants can also be tried on the brick without compiling; they apply until the next `reset`:

```bash
echo 900 > /sys/class/tacho-motor/motor0/speed_pid/Kd
```

---

## 5. Tests

The tests run in QEMU with simulated motors, sensors, buttons and sound:

| Test | How to run |
| :--- | :--- |
| core of the library on the computer, with memory and thread checks | `system/libev3core/test/core.sh` |
| examples in the guides | `python3 system/libev3core/test/examples.py build/java/bricked.jar` |
| drivers, CPython and MicroPython | `drivers/lego-linux-drivers/test/run-qemu.sh <zImage> <dtb> <rootfs> [python]` |
| Java and its samples | `system/ev3classes/test/run-qemu.sh <zImage> <dtb> <rootfs> [programs.jar]` |
| sensors and Java samples on the computer, with screenshots | `system/ev3classes/test/run-samples.sh <output of build_java.sh> <folder for pictures>` |
| how long a Java program takes to start | `system/ev3classes/test/run-qemu.sh` with `BENCH=1` |
| motor regulation | `test/regulator.c`, see [chapter 4](#4-motor-regulation) |
| PRU1 firmware, instruction by instruction, with models of the motors | `cd drivers/lego-linux-drivers && gcc -O2 -Iinclude -Iev3 test/pru.c -lm -o /tmp/pru && /tmp/pru ev3/firmware/ev3-pru1.fw` |
| Python samples | `python3 system/python_samples/test/run.py system/libev3core/bindings/python system/python_samples hello.py …` |
| network, menu and sound | `system/ev3netd/test/run-qemu.sh`, see [chapter 04](./04-network-bluetooth-and-usb.md) |
