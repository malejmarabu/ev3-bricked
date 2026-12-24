# 07 — Python and MicroPython

`ev3core` controls the whole brick. The same program runs in both interpreters:

| | Python (CPython 3.13) | MicroPython 1.25 |
| :--- | :--- | :--- |
| Command | `python3` | `micropython` |
| Best for | libraries and larger programs | quick startup and low memory use |

## 1. First program

Save it as `ahoj.py` in `/home/root/bricked/programs` and run it from the menu under `Programs`.

```python
#!/usr/bin/micropython
from ev3core import *

Display.text(10, 10, "Hello!")
Display.update()
Sound.beep()
Buttons.wait()
```

The first line chooses the interpreter. If it contains the word `micropython`, the menu uses MicroPython; otherwise it uses Python.

The output of `print()` and errors are shown directly in the menu. Hold the Back button to end the program.

## 2. Motors

```python
from ev3core import *

motor = Motor(Port.A)
motor.run_angle(360)                        # one turn, waits for it to finish
motor.run_angle(-360, speed=800)            # back and faster
motor.run_time(2000, 300, wait=False)       # 2 s, the program keeps running
print(motor.position, motor.speed)
if not motor.wait(5000):
    print("the motor did not finish in time")
motor.run(400)                              # until stop() is called
motor.stop()
```

- Angles are in degrees, speeds in degrees per second and times in milliseconds.
- Movements wait until they finish. With `wait=False` the program continues at once.
- The `stop` parameter decides what the motor does at the target: `Stop.COAST` coasts freely, `Stop.BRAKE` brakes and `Stop.HOLD` holds the position.
- `Motor(Port.A, reverse=True)` turns the motor the other way.

Two motors at once:

```python
from ev3core import *

left, right = Motor(Port.B), Motor(Port.C)
left.run_angle(720, wait=False)
right.run_angle(360, wait=False)
wait_all_stopped([left, right])
```

## 3. A robot with two wheels

```python
from ev3core import *

robot = DriveBase(Motor(Port.B), Motor(Port.C), wheel_diameter=56, axle_track=114)
robot.straight(300)             # 300 mm straight ahead
robot.turn(90)                  # turn left on the spot
robot.arc(200, 180)             # a semicircle with a radius of 200 mm
print(robot.distance, robot.angle)
```

`wheel_diameter` is the wheel diameter and `axle_track` the distance between the wheels, both in millimeters. If the robot travels too little or too much, adjust `wheel_diameter`. If it turns incorrectly, adjust `axle_track`.

## 4. Sensors

```python
from ev3core import *

button = TouchSensor(Port.S1)
eyes = UltrasonicSensor(Port.S4)
robot = DriveBase(Motor(Port.B), Motor(Port.C))

robot.drive(200)
while eyes.distance > 150 and not button.is_pressed:
    pass
robot.stop()
```

| Class | Values |
| :--- | :--- |
| `TouchSensor` | `is_pressed` |
| `ColorSensor` | `color`, `reflected`, `ambient`, `rgb` |
| `UltrasonicSensor` | `distance` in millimeters |
| `GyroSensor` | `angle`, `rate`, `reset()` |
| `InfraredSensor` | `proximity`, `beacon()`, `button()` |
| `LightSensor`, `SoundSensor` (NXT) | `reflected`, `ambient`; `level` |

The sensor switches itself to the mode it needs. Switching takes about 0.2 seconds, so do not alternate between, for example, `color` and `reflected` in a fast loop.

For sensors from other manufacturers there is the generic `Sensor` class. `modes` lists the modes, `sensor.mode = "NAME"` switches the mode and `value()` or `values()` reads the values.

## 5. Buttons, lights, sound and display

```python
from ev3core import *

x = 80
while True:
    Display.clear()
    Display.circle(x, 60, 10, fill=True)
    Display.text(0, 0, "Back = exit")
    Display.update()                        # only now is the image visible
    button = Buttons.wait()
    if button == Button.LEFT:
        x -= 10
    elif button == Button.RIGHT:
        x += 10
    elif button == Button.BACK:
        break
    Leds.set(LedColor.ORANGE)
    Sound.play_tone(880, 50)
    Leds.off()
```

`Sound.play_file("/home/root/ahoj.wav")` plays a WAV or RSF file. With `wait=False` it plays in the background.

## 6. Network and messages

```python
from ev3core import *

print(Network.name(), Network.address())
for network in Wifi.scan():
    print(network.name, network.signal)

with Network.connect("ev3.local") as other:
    other.send("on my way")
    print(other.receive(5000))
```

The other side waits for a connection with `Network.accept()`. A message is one line of text. More in the [network chapter](./04-network-bluetooth-and-usb.md).

## 7. Events

`on_stop` and `on_event` call your function in another thread. An error in the function is printed, but further events keep coming.

```python
from ev3core import *
import time

def pressed(button, is_down):
    if is_down:
        Sound.beep()

Buttons.on_event(pressed)
time.sleep(10)
```

## 8. Errors

When something goes wrong, an `OSError` is raised and tells you why:

```python
from ev3core import *

try:
    motor = Motor(Port.D)
except OSError as error:
    print(error)                            # motor D is not connected
```

A disconnected motor or sensor works again when you plug it back in. The program does not have to be started again.

## 9. Speed

The actual work is done by the C++ library. Python only passes it the command, so the motors run just as accurately as from C++.

- For low-power waiting, use `wait()`, `Buttons.wait()` or `time.sleep()`. An empty loop keeps the whole processor busy.
- Draw the whole image into `Display` and call `update()` once.
- Run shorter programs in MicroPython; it starts much faster.

## 10. Samples

They are in the menu under `Samples > python`, with the source code in `system/python_samples`.

| Sample | What it shows |
| :--- | :--- |
| `hello`, `bouncing_ball`, `piano` | display, lights, sound and buttons |
| `motor`, `drive_square` | motors and drive base |
| `sensors` | all connected sensors |
| `avoid_obstacles`, `follow_line`, `remote_control` | complete robots |
| `network`, `messages` | network |

On the brick, Python is missing the `dbm` and `pydoc` modules and a certificate list for HTTPS.
