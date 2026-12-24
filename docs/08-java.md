# 08 — Java

New programs use the classes from the `dev.bricked` package. The brick runs Java 8.

## 1. First program

```java
import dev.bricked.*;

public class Hello {
    public static void main(String[] args) {
        Display.text(10, 10, "Hello!");
        Display.update();
        Sound.beep();
        Buttons.await();
    }
}
```

Compiling on a computer and copying to the brick:

```bash
javac --release 8 -cp build/java/bricked.jar -d classes Hello.java
jar cfe Hello.jar Hello -C classes .
scp Hello.jar root@ev3.local:/home/root/bricked/programs/
```

The menu runs a `.jar` file that has its main class recorded inside it (`jar cfe`).

## 2. Motors

```java
import dev.bricked.*;

public class Motors {
    public static void main(String[] args) {
        Motor motor = new Motor(Port.A);
        motor.runAngle(360);                            // one turn, waits until it finishes
        motor.runTime(2000, 300, Stop.COAST, false);    // the program continues
        System.out.println(motor.getPosition());
        motor.await(5000);

        Motor left = new Motor(Port.B), right = new Motor(Port.C);
        left.runAngle(720, 360, Stop.HOLD, false);
        right.runAngle(360, 360, Stop.HOLD, false);
        Motor.awaitAllStopped(left, right);
    }
}
```

- Angles are in degrees, speeds in degrees per second and times in milliseconds.
- The wait method is called `await`, because every object in Java already has a `wait` method.
- `Stop` determines what the motor does at the target: `COAST` coasts freely to a stop, `BRAKE` brakes and `HOLD` holds the position.

## 3. Robot and sensors

```java
import dev.bricked.*;

public class Robot {
    public static void main(String[] args) {
        DriveBase robot = new DriveBase(new Motor(Port.B), new Motor(Port.C), 56, 114);
        UltrasonicSensor eyes = new UltrasonicSensor(Port.S4);
        robot.drive(200);
        while (eyes.getDistance() > 150) {}
        robot.stop();
        robot.turn(90);
    }
}
```

The numbers 56 and 114 are the wheel diameter and the distance between the wheels in millimetres. The sensor switches to the required mode on its own, which takes about 0.2 seconds. Therefore, do not alternate values from different modes in a fast loop.

## 4. Events

```java
import dev.bricked.*;

public class Events {
    public static void main(String[] args) throws InterruptedException {
        Buttons.onEvent((button, pressed) -> Leds.set(pressed ? LedColor.ORANGE : LedColor.OFF));
        Thread.sleep(10000);
    }
}
```

The function is called from another thread. An exception in it is printed, but further events keep arriving.

## 5. Network and messages

```java
import dev.bricked.*;

public class Message {
    public static void main(String[] args) {
        for (WifiNetwork network : Wifi.scan()) System.out.println(network.name + " " + network.signal);
        try (Connection other = Network.connect("ev3.local", Network.PORT)) {
            other.send("moving");
            System.out.println(other.receive(5000));    // null when the time is up
        }
    }
}
```

## 6. Errors

When something fails, a `DeviceException` is thrown and says why:

```java
import dev.bricked.*;
import dev.bricked.hardware.DeviceException;

public class Errors {
    public static void main(String[] args) {
        try {
            new Motor(Port.D);
        } catch (DeviceException e) {
            System.out.println(e.getMessage());         // motor D is not connected
        }
    }
}
```

A disconnected motor or sensor works again when you plug it back in.

## 7. Legacy leJOS packages

The packages under `dev.bricked` are useful for what the main classes do not have: navigation, filters, robot behaviour and sensors from other manufacturers. Use the display in one program in only one way, either `Display` or `LCD`. Each has its own image.

The API is based on leJOS EV3 but continues to be developed independently. **Programs for leJOS do not work on the brick**; they need to be modified and recompiled. What is different:

| Area | Change |
| :--- | :--- |
| Packages | `lejos.*` is named `dev.bricked.*`. |
| Motors | The driver in the kernel regulates position and speed. The default acceleration is 2000 °/s² (6000 in leJOS). `setAcceleration`, `synchronizeWith`, stall detection and listeners keep working. |
| Sound | Plays WAV and RSF the same way as the menu and follows the brick's volume. |
| Network | It is in the `dev.bricked` package: `Network`, `Wifi`, `Bluetooth`, `Usb` and `Connection`. `LocalWifiDevice` is gone; `LocalBTDevice` remains for connecting to an NXT. |
| Sensors | Every class has direct getters, see [chapter 7](./08-java.md#7-legacy-lejos-packages). Fixed units and bugs: `MindsensorsDistanceSensorV2`, `MindsensorsLineLeader`, `MindsensorsCompass`, `HiTechnicBarometer`, `DexterPressureSensor250/500`. The new `PortInfo` class reads any connected sensor without knowing its type. |
| Errors | `DeviceException` contains the reason, for example a missing motor or a port that is already in use. |

Controlling another brick via RMI, the leJOS menu (`remote.ev3`, `RemoteEV3`) and the RCX protocol are missing, because there is nobody to talk to on the other side.

JNA, D-Bus for Java and direct access to devices of the original firmware (`/dev/lms_*`) have been removed. There is a single path into the system: `EV3NativeBridge` → `libev3native.so` → `libev3core.so`.

## 8. Sensors in the older packages

A value is read with a single call; the sensor mode switches by itself:

```java
EV3UltrasonicSensor eyes = new EV3UltrasonicSensor(SensorPort.S1);
if (eyes.getDistanceCm() < 20)
    motor.stop();
```

| Sensor | Getters |
| :--- | :--- |
| `EV3TouchSensor`, `NXTTouchSensor` | `isPressed()` |
| `EV3ColorSensor` | `getColorID()`, `getReflectedLight()`, `getAmbientLight()`, `getRgb()` |
| `EV3UltrasonicSensor`, `NXTUltrasonicSensor` | `getDistanceCm()`, `getDistanceMeters()`, `isObjectDetected()` |
| `EV3GyroSensor` | `getAngle()`, `getAngularVelocity()`, `reset()` |
| `EV3IRSensor` | `getDistanceCm()`, `getBeaconHeading(channel)`, `getBeaconDistance(channel)`, `isBeaconVisible(channel)`, `getRemoteCommand(channel)` |
| light sensors | `getReflectedLight()`, `getAmbientLight()` in percent |
| others (HiTechnic, Mindsensors, Dexter) | `getAcceleration()`, `getHeading()`, `getPressure()`, `getTemperature()` (°C) and similar |

Switching the mode takes about 0.2 seconds. When a program alternates getters from different modes of one sensor, it therefore reads slowly.

`SampleProvider` and `fetchSample()` remain for filters (the `robotics.filter` package) and custom processing.

## 9. The `jrun` launcher

```sh
jrun -jar program.jar [arguments]
jrun -cp directory MainClass [arguments]
```

`jrun` finds the main class in the file, adds the API and the native library, and starts the JVM. Further JVM options are set in `EV3BOOT.INI` (`JVM_MEMORY`, `JVM_OPTS`).

## 10. Quick start

During the system build, `scripts/build_java_cache.sh` prepares the class archive `classes.jsa`. The JVM just maps it into memory and does not need to read, verify or unpack the classes.

- The archive is valid only for the same paths and file times as on the brick. It is therefore created by the Java from the brick, run through `qemu-arm` in the finished system. **After replacing `bricked.jar` or `rt.jar` directly on the brick it stops being valid**: programs will keep running, but will start more slowly.
- `bricked.jar` is attached via `-Xbootclasspath/a` because of the archive.
- The list of classes is in `scripts/java-classes.txt`. A test with `CLASSES=1` prints a new one.
- `bricked.jar` is not compressed, so the brick reads it faster.

## 11. Building

```bash
system/build_java.sh <output directory>     # bricked.jar and samples/*.jar
make -C system/libev3native                # libev3native.so
```

Your own program is compiled with `javac --release 8 -cp bricked.jar`.

## 12. Samples

The source code is in `system/java_samples/src/dev/bricked/samples`; on the brick they are launched from the menu. Each sample first prints what it needs.

| Sample | What it shows | Needs |
| :--- | :--- | :--- |
| `HelloWorld` | text, LEDs and sound | |
| `DriveSquare` | driving in a square with the common API | motors B and C |
| `Messages` | messages from a computer or another brick | network |
| `GraphicsTest` | fonts, shapes, images and animation | |
| `MotorStudio` | controlling motors with the buttons | motors |
| `SensorStudio` | values and modes of all sensors | sensors |
| `SensorFilter` | custom value filter | color sensor in 3 |
| `Publish` | sensors on a web page | network |
| `BumperCar` | robot behaviour (`Behavior`, `Arbitrator`) | motors B and C, infrared sensor in 4 |
| `Follow` | driving after an infrared beacon | motors B and C, infrared sensor in 4, remote control |
| `PilotParams` | setting the robot dimensions for the next three samples | |
| `Chassis` | driving with the remote control and calculating the position | chassis, infrared sensor in 4, remote control |
| `PilotTester` | accuracy of driving in a square | chassis |
| `MapTest` | finding a path in a map and driving it | chassis |
| `MCLTest` | determining the position from measured distances (simulation) | |

The `original` folder contains the original leJOS samples, modified only for the new API. `MapTest` and `MCLTest` in it need the leJOS program on a computer.
