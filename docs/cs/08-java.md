# 08 — Java

Nové programy používají třídy z balíčku `dev.bricked`. Na kostce běží Java 8.

## 1. První program

```java
import dev.bricked.*;

public class Hello {
    public static void main(String[] args) {
        Display.text(10, 10, "Ahoj!");
        Display.update();
        Sound.beep();
        Buttons.await();
    }
}
```

Překlad na počítači a zkopírování do kostky:

```bash
javac --release 8 -cp build/java/bricked.jar -d classes Hello.java
jar cfe Hello.jar Hello -C classes .
scp Hello.jar root@ev3.local:/home/root/bricked/programs/
```

Menu spustí soubor `.jar`, který má v sobě napsanou hlavní třídu (`jar cfe`).

## 2. Motory

```java
import dev.bricked.*;

public class Motors {
    public static void main(String[] args) {
        Motor motor = new Motor(Port.A);
        motor.runAngle(360);                            // jedna otáčka, počká na konec
        motor.runTime(2000, 300, Stop.COAST, false);    // program běží dál
        System.out.println(motor.getPosition());
        motor.await(5000);

        Motor left = new Motor(Port.B), right = new Motor(Port.C);
        left.runAngle(720, 360, Stop.HOLD, false);
        right.runAngle(360, 360, Stop.HOLD, false);
        Motor.awaitAllStopped(left, right);
    }
}
```

- Úhly jsou ve stupních, rychlosti ve stupních za sekundu a časy v milisekundách.
- Čekání se jmenuje `await`, protože metodu `wait` má v Javě už každý objekt.
- `Stop` určuje, co motor udělá v cíli: `COAST` volně doběhne, `BRAKE` zabrzdí a `HOLD` drží polohu.

## 3. Robot a senzory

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

Čísla 56 a 114 jsou průměr a vzdálenost kol v milimetrech. Senzor se sám přepne do potřebného režimu, což trvá asi 0,2 sekundy. V rychlé smyčce proto nestřídej hodnoty z různých režimů.

## 4. Události

```java
import dev.bricked.*;

public class Events {
    public static void main(String[] args) throws InterruptedException {
        Buttons.onEvent((button, pressed) -> Leds.set(pressed ? LedColor.ORANGE : LedColor.OFF));
        Thread.sleep(10000);
    }
}
```

Funkce se volá z jiného vlákna. Výjimka v ní se vypíše, ale další události chodí dál.

## 5. Síť a zprávy

```java
import dev.bricked.*;

public class Message {
    public static void main(String[] args) {
        for (WifiNetwork network : Wifi.scan()) System.out.println(network.name + " " + network.signal);
        try (Connection other = Network.connect("ev3.local", Network.PORT)) {
            other.send("jedu");
            System.out.println(other.receive(5000));    // null, když čas vypršel
        }
    }
}
```

## 6. Chyby

Když něco nejde, vznikne `DeviceException` a řekne proč:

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

Odpojený motor nebo senzor zase funguje, když ho zapojíš zpátky.

## 7. Starší balíčky z leJOS

Balíčky pod `dev.bricked` se hodí na to, co hlavní třídy nemají: navigaci, filtry, chování robota a senzory jiných výrobců. Displej používej v jednom programu jen jedním způsobem, buď `Display`, nebo `LCD`. Každý má vlastní obraz.

API vychází z leJOS EV3, ale dál se vyvíjí samostatně. **Programy pro leJOS na kostce nefungují**, je potřeba je upravit a přeložit znovu. Co je jinak:

| Oblast | Změna |
| :--- | :--- |
| Balíčky | `lejos.*` se jmenuje `dev.bricked.*`. |
| Motory | Polohu a rychlost reguluje ovladač v jádře. Výchozí zrychlení je 2000 °/s² (v leJOS 6000). `setAcceleration`, `synchronizeWith`, hlídání zablokování i posluchači fungují dál. |
| Zvuk | Hraje WAV a RSF stejnou cestou jako menu a řídí se hlasitostí kostky. |
| Síť | Je v balíčku `dev.bricked`: `Network`, `Wifi`, `Bluetooth`, `Usb` a `Connection`. `LocalWifiDevice` je pryč, `LocalBTDevice` zůstal pro spojení s NXT. |
| Senzory | Každá třída má přímé gettery, viz [kapitola 7](#7-starší-balíčky-z-lejos). Opravené jednotky a chyby: `MindsensorsDistanceSensorV2`, `MindsensorsLineLeader`, `MindsensorsCompass`, `HiTechnicBarometer`, `DexterPressureSensor250/500`. Nová třída `PortInfo` přečte jakýkoli připojený senzor bez znalosti typu. |
| Chyby | `DeviceException` obsahuje důvod, například chybějící motor nebo port, který už je použitý. |

Chybí ovládání cizí kostky přes RMI a menu leJOS (`remote.ev3`, `RemoteEV3`) a protokol RCX, protože na druhé straně nemají s kým mluvit.

JNA, D-Bus pro Javu a přímý přístup k zařízením originálního firmwaru (`/dev/lms_*`) byly odstraněny. Do systému vede jediná cesta: `EV3NativeBridge` → `libev3native.so` → `libev3core.so`.

## 8. Senzory ve starších balíčcích

Hodnota se čte jedním voláním, režim senzoru se přepne sám:

```java
EV3UltrasonicSensor eyes = new EV3UltrasonicSensor(SensorPort.S1);
if (eyes.getDistanceCm() < 20)
    motor.stop();
```

| Senzor | Gettery |
| :--- | :--- |
| `EV3TouchSensor`, `NXTTouchSensor` | `isPressed()` |
| `EV3ColorSensor` | `getColorID()`, `getReflectedLight()`, `getAmbientLight()`, `getRgb()` |
| `EV3UltrasonicSensor`, `NXTUltrasonicSensor` | `getDistanceCm()`, `getDistanceMeters()`, `isObjectDetected()` |
| `EV3GyroSensor` | `getAngle()`, `getAngularVelocity()`, `reset()` |
| `EV3IRSensor` | `getDistanceCm()`, `getBeaconHeading(kanál)`, `getBeaconDistance(kanál)`, `isBeaconVisible(kanál)`, `getRemoteCommand(kanál)` |
| světelné | `getReflectedLight()`, `getAmbientLight()` v procentech |
| ostatní (HiTechnic, Mindsensors, Dexter) | `getAcceleration()`, `getHeading()`, `getPressure()`, `getTemperature()` (°C) a podobně |

Přepnutí režimu trvá asi 0,2 sekundy. Když program střídá gettery z různých režimů jednoho senzoru, čte proto pomalu.

`SampleProvider` a `fetchSample()` zůstávají pro filtry (balíček `robotics.filter`) a vlastní zpracování.

## 9. Spouštěč `jrun`

```sh
jrun -jar program.jar [argumenty]
jrun -cp složka HlavníTřída [argumenty]
```

`jrun` najde v souboru hlavní třídu, přidá API a nativní knihovnu a spustí JVM. Další volby JVM se nastavují v `EV3BOOT.INI` (`JVM_MEMORY`, `JVM_OPTS`).

## 10. Rychlý start

Při sestavení systému připraví `scripts/build_java_cache.sh` archiv tříd `classes.jsa`. JVM si ho jen namapuje do paměti a nemusí třídy číst, kontrolovat ani rozbalovat.

- Archiv platí jen pro stejné cesty a časy souborů jako na kostce. Vytváří ho proto Java z kostky spuštěná přes `qemu-arm` v hotovém systému. **Po výměně `bricked.jar` nebo `rt.jar` přímo na kostce přestane platit**: programy poběží dál, ale budou startovat pomaleji.
- `bricked.jar` je kvůli archivu připojen přes `-Xbootclasspath/a`.
- Seznam tříd je v `scripts/java-classes.txt`. Nový vypíše test s `CLASSES=1`.
- `bricked.jar` není komprimovaný, kostka ho tak čte rychleji.

## 11. Sestavení

```bash
system/build_java.sh <výstupní složka>     # bricked.jar a samples/*.jar
make -C system/libev3native                # libev3native.so
```

Vlastní program se překládá s `javac --release 8 -cp bricked.jar`.

## 12. Ukázky

Zdrojové kódy jsou v `system/java_samples/src/dev/bricked/samples`, na kostce se spouští z menu. Každá ukázka nejdřív napíše, co potřebuje.

| Ukázka | Co ukazuje | Potřebuje |
| :--- | :--- | :--- |
| `HelloWorld` | text, LED a zvuk | |
| `DriveSquare` | jízdu do čtverce ve společném API | motory B a C |
| `Messages` | zprávy z počítače nebo jiné kostky | síť |
| `GraphicsTest` | písma, tvary, obrázky a animaci | |
| `MotorStudio` | ovládání motorů tlačítky | motory |
| `SensorStudio` | hodnoty a režimy všech senzorů | senzory |
| `SensorFilter` | vlastní filtr hodnot | barevný senzor v 3 |
| `Publish` | senzory na webové stránce | síť |
| `BumperCar` | chování robota (`Behavior`, `Arbitrator`) | motory B a C, infračervený senzor v 4 |
| `Follow` | jízdu za infračerveným majákem | motory B a C, infračervený senzor v 4, ovladač |
| `PilotParams` | nastavení rozměrů robota pro další tři ukázky | |
| `Chassis` | jízdu ovladačem a výpočet polohy | podvozek, infračervený senzor v 4, ovladač |
| `PilotTester` | přesnost jízdy do čtverce | podvozek |
| `MapTest` | hledání cesty v mapě a její projetí | podvozek |
| `MCLTest` | určení polohy z měřených vzdáleností (simulace) | |

Složka `original` obsahuje původní ukázky z leJOSu upravené jen pro nové API. `MapTest` a `MCLTest` v ní potřebují program leJOSu na počítači.
