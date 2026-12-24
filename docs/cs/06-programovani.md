# 06 — Programování kostky: C++, Python, MicroPython a Java

Všechny jazyky používají stejnou knihovnu `libev3core`. Motor, senzor, zvuk i síť se proto chovají všude stejně a oprava na jednom místě platí pro všechny.

```
  program v C++    Python        MicroPython     Java (dev.bricked.*)
       │           ev3core.py    ev3core.py      bricked.jar
       │              │ _ev3.so     │ _ev3.py (ffi)  │ libev3native.so (JNI)
       │              └──────┬──────┘                │
       │                     ▼                       │
       │          C ABI (ev3/c_api.h) ◄──────────────┘
       ▼                     │
  libev3core.so  ◄───────────┘        ev3menu a ev3ctl ji používají přímo
       │
       ├── ovladače v jádře (motory, senzory, displej, tlačítka, LED, zvuk)
       └── ev3netd (Wi-Fi, Bluetooth, USB)
```

Co platí ve všech jazycích:

- Úhly jsou ve stupních, rychlosti ve stupních za sekundu, časy v milisekundách. Vzdálenosti jsou v milimetrech.
- Když motor nebo senzor chybí, chyba řekne, na kterém portu. Po zapojení zase funguje.
- Funkce se dají volat z více vláken.
- Po konci programu menu zastaví motory, zvuk i procesy, které program nechal běžet.
- Regulaci motorů dělá ovladač v jádře, ne program. Pomalejší jazyk proto nejezdí hůř, viz [kapitola 4](#4-regulace-motorů).

---

## 1. Dokumentace jazyků

| Jazyk | Průvodce s příklady | Reference všech tříd |
| :--- | :--- | :--- |
| Python, MicroPython | [07 — Python](./07-python.md) | `output/docs/python/index.html` |
| Java | [08 — Java](./08-java.md) | `output/docs/java/index.html` (Javadoc) |
| C++ | [09 — C++](./09-cpp.md) | `output/docs/cpp/index.html` |
| C a další jazyky | [10 — C](./10-c.md) | `output/docs/c/index.html` |

Reference se vytvoří z komentářů v kódu příkazem `make docs`. Úvodní stránka je `output/docs/index.html`. Když nějaká veřejná funkce nemá popis, příkaz skončí chybou.

---

## 2. Společné API

Všechny jazyky mají stejné třídy a stejné metody. Liší se jen zápisem, který je v daném jazyce zvykem:

| | C++ | Python, MicroPython | Java |
| :--- | :--- | :--- | :--- |
| Začátek programu | `#include <ev3/ev3.hpp>` | `from ev3core import *` | `import dev.bricked.*;` |
| Metoda | `motor.run_angle(360)` | `motor.run_angle(360)` | `motor.runAngle(360)` |
| Hodnota | `sensor.distance()` | `sensor.distance` | `sensor.getDistance()` |
| Změna hodnoty | `sensor.set_mode("…")` | `sensor.mode = "…"` | `sensor.setMode("…")` |
| Čekání | `motor.wait()` | `motor.wait()` | `motor.await()` |
| Konstanta | `Stop::Hold` | `Stop.HOLD` | `Stop.HOLD` |
| Nic (čas vypršel) | prázdný `std::optional` | `None` | `null` |
| Chyba | návratová hodnota | `OSError` | `DeviceException` |

V Javě je `await`, protože metodu `wait` má už každý objekt.

| Třída | Co umí (zápis Pythonu) |
| :--- | :--- |
| `Motor` | `position`, `speed`, `max_speed`, `name`, `is_running`, `is_stalled`, `is_holding`, `run`, `run_direct`, `run_angle`, `run_target`, `run_time`, `wait`, `stop`, `hold`, `reset_position`, `set_ramp`, `on_stop` |
| `DriveBase` | `drive`, `straight`, `turn`, `arc`, `wait`, `stop`, `distance`, `angle`, `reset` |
| `Sensor` | `name`, `mode`, `modes`, `value`, `values`, `float_value`, `units`, `command` pro jakýkoli senzor |
| `TouchSensor`, `ColorSensor`, `UltrasonicSensor` | `is_pressed`; `color`, `reflected`, `ambient`, `rgb`; `distance` |
| `GyroSensor`, `InfraredSensor` | `angle`, `rate`, `reset`; `proximity`, `beacon`, `button` |
| `LightSensor`, `SoundSensor` (NXT) | `reflected`, `ambient`; `level` |
| `Buttons`, `Leds`, `Sound`, `Display`, `Battery` | tlačítka, světla, zvuk, displej a baterie |
| `Network` | `address`, `name`, `set_name`, `use_dhcp`, `set_address`, `status`, `connect`, `accept` |
| `Wifi` | `scan`, `connect`, `disconnect`, `forget`, `network`, `address`, `set_enabled` |
| `Bluetooth` | `scan`, `devices`, `pair`, `pairing_request`, `answer`, `connect`, `disconnect`, `forget`, `open_serial`, `name`, `set_name`, `set_visible`, `set_enabled` |
| `Usb` | `mode`, `set_mode`, `is_connected` |
| `Connection` | `send`, `receive`, `wait`, `close`, `address`: zprávy mezi kostkami a počítačem, viz [kapitola 04](./04-sit-bluetooth-a-usb.md#61-zprávy-mezi-kostkami-a-počítačem) |

Stejný program ve všech jazycích:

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

Seznam všech názvů je v `system/libev3core/bindings/api.txt`. Program `system/libev3core/test/api.py <bricked.jar>` kontroluje, že je mají všechny jazyky. Jak přidat novou funkci, popisuje [průvodce pro C](./10-c.md#4-napojení-dalšího-jazyka).

---

## 3. Příkaz `ev3ctl`

Ovládání a kontrola z příkazové řádky:

```sh
ev3ctl battery
ev3ctl motor A angle 360 500
ev3ctl motor A stop
ev3ctl sensor 1
ev3ctl sensor 1 mode COL-REFLECT
ev3ctl play /home/root/ahoj.wav
```

S `--json` vypíše stav pro skripty. Všechny příkazy ukáže `ev3ctl` bez parametrů.

---

## 4. Regulace motorů

Ovladač (`motors/tacho_motor_regulator.c`) pro každý pohyb vypočítá plán: kde má motor v každém okamžiku být a jak rychle se má točit. Plynule se rozjede, plynule zastaví a skončí přesně v cíli. Výkon se počítá hlavně z plánu, naměřená poloha a rychlost ho jen opravují.

- Nový pohyb naváže na rychlost předchozího, bez cuknutí.
- Když motor nestíhá (slabá baterie, velká zátěž), plán na něj počká. Motor pak ztrátu nedohání.
- Výchozí rozjezd z nuly na plnou rychlost trvá 0,5 s. Mění ho `set_ramp(rozjezd, dojezd)`, v Javě `setRamp`.
- `DriveBase` rozjíždí v zatáčce obě kola úměrně, takže robot drží oblouk i při rozjezdu.

Konstanty jsou v `motors/ev3_motor_defs.c`. Našel je program `test/regulator.c`, který spustí stejnou regulaci na počítači s modelem motoru a vypíše, o kolik motor přejede a jak kolísá výkon při stálé rychlosti:

```bash
cd drivers/lego-linux-drivers && gcc -O2 -Iinclude test/regulator.c -lm -o /tmp/regulator && /tmp/regulator
```

Střední motor má mírnější konstanty než velký. Má tak lehký rotor, že zareaguje dřív, než se změří jeho rychlost (měření trvá aspoň 20 ms); se silnější regulací se rozkmitá a cuká sebou. Konstanty jde zkusit i na kostce bez překladu, platí do příštího `reset`:

```bash
echo 900 > /sys/class/tacho-motor/motor0/speed_pid/Kd
```

---

## 5. Testy

Testy běží v QEMU se simulovanými motory, senzory, tlačítky a zvukem:

| Test | Spuštění |
| :--- | :--- |
| jádro knihovny na počítači, s kontrolou paměti a vláken | `system/libev3core/test/core.sh` |
| příklady v průvodcích | `python3 system/libev3core/test/examples.py build/java/bricked.jar` |
| ovladače, CPython a MicroPython | `drivers/lego-linux-drivers/test/run-qemu.sh <zImage> <dtb> <rootfs> [python]` |
| Java a její ukázky | `system/ev3classes/test/run-qemu.sh <zImage> <dtb> <rootfs> [programy.jar]` |
| senzory a ukázky v Javě na počítači, se snímky obrazovek | `system/ev3classes/test/run-samples.sh <výstup build_java.sh> <složka pro snímky>` |
| doba startu programu v Javě | `system/ev3classes/test/run-qemu.sh` s `BENCH=1` |
| regulace motorů | `test/regulator.c`, viz [kapitola 4](#4-regulace-motorů) |
| ukázky v Pythonu | `python3 system/python_samples/test/run.py system/libev3core/bindings/python system/python_samples hello.py …` |
| síť, menu a zvuk | `system/ev3netd/test/run-qemu.sh`, viz [kapitola 04](./04-sit-bluetooth-a-usb.md) |
