# 13 — App for Android

With your phone you can make whatever controller you need. The app can also run and write programs, and it shows the brick's display, motors and sensors.

![Driving the vehicle](../tools/android/images/drive.png)

## 1. Installation

You need Android 8 or newer, and the brick needs a system that has the driving service. Update an older card first (chapter 11, part 8).

Copy `ev3-bricked-<version>.apk` to the phone and open it. The phone asks once whether it may install apps from this source. From a computer, you can also use `adb install`.

## 2. Connection

Tap **Connect** in the top right corner.

- **Bluetooth**: on the brick, turn on visibility in the Bluetooth settings; on the phone, tap **Search** and confirm the pairing on both sides. Next time, just choose the name.
- **Wi-Fi**: the brick and the phone must be on the same network, and the phone must have connected to the brick once over Bluetooth. That is when it gets the key without which the brick lets nobody in over Wi-Fi.

The last brick connects automatically. When the connection drops, the app tries to restore it.

## 3. Vehicle

**New vehicle** asks how it turns and sets up the controls:

| Type | Motors |
| :--- | :--- |
| Like a tank | turns by running the left and right sides at different speeds |
| Like a car | one set of motors drives and another turns the wheels |
| Something else | does not drive, for example a crane |

Each of the four motors has its own role. Two motors on the same side can both drive. The rest are **helper** motors, for example for an arm or a lift, and are controlled by two buttons, a speed slider or an angle slider.

You can drive with a joystick, two levers, sliders, a steering wheel or by tilting the phone. You set the **maximum speed, acceleration and slowing down** separately for driving and for helper motors. Finally, you choose which sensors the screen should show.

### Editing

The pencil on the drive screen turns on editing. Drag a control to move it and drag a corner to resize it.

- **Add**: a joystick, arrows, tilting, a slider, a wheel, a button, a value or the brick's display.
- **Control**: a label, a color, a dead zone, finer response around the middle, a gamepad button. A button can also run a program, play a tone or sound, turn a motor by an angle, change the light, send text to a program or a command to the system.
- **Motors**: which control turns the motor, how strongly and in which direction. A motor can have several controls; they are added together. That is also how steering with two motors works.

A motor turns in one of three ways:

| Mode | Use |
| :--- | :--- |
| Power | driving, the fastest reaction |
| Speed | arms and lifts, holds the speed even uphill |
| Angle | steering, turns to the angle and holds it. **Find the middle** turns the wheels to both ends and sets the middle |

Each motor also has its own maximum speed, acceleration and slowing down. Acceleration is the time from zero to full speed, and slowing down is the way back. When you change direction, the motor first slows down to zero and then starts moving. In angle mode, only the speed is set.

A motor with an angle slider does not move after connecting until you touch the slider. **STOP** stops everything immediately, regardless of slowing down.

A vehicle can be duplicated, shared and saved to a file.

### Gamepad

Connect it to the phone and, for each control, choose which stick or button operates it.

## 4. Latency

The number at the top is the time from sending a command to its confirmation by the brick. When the brick is silent, it grows.

- The phone always sends the whole motor state and waits for confirmation of at most two messages. Old commands therefore do not pile up.
- The brick uses only the latest message, and during driving the service takes priority over other work.
- If nothing arrives for half a second, **the motors stop**. They also stop when you leave the app.

Slower response is mainly caused by distance, noisy Wi-Fi and the brick's display on the screen. When using Bluetooth, remove the display in that case.

The program and driving normally do not share the motors: when a program runs, driving waits. In the vehicle settings you can enable **Drive while a program runs**; the program should then use other motors.

## 5. Brick, programs and more

- **Brick**: live display, buttons (you can hold them too), motors and sensors with a graph. Each part can be hidden.
- **Programs**: files on the brick, running with output, text for a program, uploading and downloading. The editor highlights Python syntax.
- **More**: terminal, a picture of the display, system messages, renaming, restart and switching off.

The program reads text from the phone as standard input:

```python
import sys
from ev3core import *

for line in sys.stdin:
    if line.strip() == "catch":
        Motor(Port.A).run_angle(90)
```

## 6. What the app cannot do

Debugging, compiling Java and C++, updating the system and installing Java. That is what a computer is for (chapter 11). But it can run a finished `.jar` or a compiled program.

## 7. Building

You need JDK 21 and the [Android SDK](https://developer.android.com/studio) in `~/android-sdk` or in `ANDROID_HOME` (`platforms;android-37.2`, `build-tools;36.0.0`).

The release workflow always builds the app. Without the author's signing key it uses a debug key and attaches the APK to the workflow run for validation, but does not include it in the release. With the signing key configured, the signed APK is included in the release.

```bash
make android               # output/tools/ev3-bricked-<version>.apk
scripts/test_android.sh    # tests against the real ev3link service with simulated motors
scripts/test_android.sh serve   # only the simulated brick; from an emulator it is at 10.0.2.2:26018
```

The source code is in `tools/android`: `link` is the connection, `drive` the motor calculations and sending, `ui` the screens. The messages are described in `system/ev3link/README.md`.
