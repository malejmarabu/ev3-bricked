# 09 — C++

Knihovna `libev3core` je základ všech jazyků a používá ji i menu. Potřebuje C++20.

## 1. První program

```cpp
#include <ev3/ev3.hpp>

int main() {
    using namespace ev3;
    Display::text(10, 10, "Ahoj!");
    Display::update();
    Sound::beep();
    Buttons::wait();
}
```

Překlad na počítači a zkopírování do kostky:

```bash
arm-linux-gnueabi-g++ -std=c++20 -O2 -march=armv5te -mfloat-abi=soft \
    -I system/libev3core/include program.cpp -L build/lib -lev3core -o program
scp program root@ev3.local:/home/root/bricked/programs/
```

Menu spustí každý soubor, který má právo ke spuštění.

| Hlavička | Obsah |
| :--- | :--- |
| `ev3.hpp` | všechno dohromady |
| `motor.hpp` | `Motor`, `DriveBase`, `wait_all_stopped` |
| `sensor.hpp` | `Sensor` a třídy jednotlivých senzorů |
| `ui.hpp` | `Buttons`, `Leds`, `Battery`, `Board` |
| `sound.hpp`, `display.hpp` | `Sound`, `Display` |
| `net.hpp` | `Network`, `Wifi`, `Bluetooth`, `Usb`, `Connection` |
| `port.hpp` | `DevicePort` pro zařízení, která kostka nepozná |

## 2. Motory

```cpp
#include <cstdio>
#include <ev3/motor.hpp>

int main() {
    using namespace ev3;
    Motor motor(Port::A);
    motor.run_angle(360);                               // jedna otáčka, počká na konec
    motor.run_time(2000, 300, Stop::Coast, false);      // program běží dál
    std::printf("%d\n", motor.position());
    motor.wait(5000);

    Motor left(Port::B), right(Port::C);
    left.run_angle(720, 360, Stop::Hold, false);
    right.run_angle(360, 360, Stop::Hold, false);
    wait_all_stopped({left, right});
}
```

Úhly jsou ve stupních, rychlosti ve stupních za sekundu a časy v milisekundách. `Stop` určuje, co motor udělá v cíli: `Coast` volně doběhne, `Brake` zabrzdí a `Hold` drží polohu.

## 3. Robot a senzory

```cpp
#include <ev3/motor.hpp>
#include <ev3/sensor.hpp>

int main() {
    using namespace ev3;
    Motor left(Port::B), right(Port::C);
    DriveBase robot(left, right, 56, 114);              // průměr a vzdálenost kol v mm
    UltrasonicSensor eyes(Port::S4);

    robot.drive(200);
    while (eyes.is_connected() && eyes.distance() > 150) {}
    robot.stop();
    robot.turn(90);
}
```

Motory musí existovat déle než `DriveBase`. Senzor se sám přepne do potřebného režimu, což trvá asi 0,2 sekundy.

## 4. Chyby

Knihovna nevyhazuje výjimky. Funkce vrací `false`, nulu nebo prázdný `std::optional` a důvod řekne `last_error()`:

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

`last_error()` patří vláknu, které funkci volalo. Zvuk má vlastní `Sound::last_error()`, síť vrací `net::Result` s textem chyby a `Connection` má `error()`.

Odpojený motor nebo senzor zase funguje, když ho zapojíš zpátky.

## 5. Vlákna a události

Všechny funkce se dají volat z více vláken. `on_stop` a `on_event` volají tvoji funkci v jiném vlákně:

```cpp
#include <ev3/ev3.hpp>
#include <thread>

int main() {
    using namespace ev3;
    Buttons::on_event([](Button, bool pressed) { Leds::set(pressed ? LedColor::Orange : LedColor::Off); });
    std::this_thread::sleep_for(std::chrono::seconds(10));
}
```

## 6. Síť a zprávy

```cpp
#include <cstdio>
#include <ev3/net.hpp>

int main() {
    using namespace ev3;
    for (const auto& network : Wifi::scan()) std::printf("%s %d\n", network.name.c_str(), network.signal);

    Connection other = Network::connect("ev3.local");
    if (!other) return std::printf("%s\n", other.error().c_str()), 1;
    other.send("jedu");
    if (const auto answer = other.receive(5000)) std::printf("%s\n", answer->c_str());
}
```

## 7. Jak je knihovna rychlá

- Soubory ovladačů zůstávají otevřené, takže přečtení hodnoty je jedno volání jádra.
- Čekání na motor nebo tlačítko spí v jádře a nezatěžuje procesor.
- Kreslení probíhá v paměti a `Display::update()` pošle hotový obraz.

Testy jádra spustíš na počítači bez kostky příkazem `system/libev3core/test/core.sh`.
