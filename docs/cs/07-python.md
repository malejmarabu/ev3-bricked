# 07 — Python a MicroPython

Modul `ev3core` ovládá celou kostku. Stejný program běží v obou interpretech:

| | Python (CPython 3.13) | MicroPython 1.25 |
| :--- | :--- | :--- |
| Příkaz | `python3` | `micropython` |
| Vhodný pro | knihovny a větší programy | rychlý start a málo paměti |

## 1. První program

Ulož ho jako `ahoj.py` do `/home/root/bricked/programs` a spusť v menu přes `Programs`.

```python
#!/usr/bin/micropython
from ev3core import *

Display.text(10, 10, "Ahoj!")
Display.update()
Sound.beep()
Buttons.wait()
```

První řádek vybírá interpret. Když v něm je slovo `micropython`, menu použije MicroPython, jinak Python.

Výpis z `print()` i chyby vidíš přímo v menu. Program ukončíš podržením tlačítka Back.

## 2. Motory

```python
from ev3core import *

motor = Motor(Port.A)
motor.run_angle(360)                        # jedna otáčka, počká na konec
motor.run_angle(-360, speed=800)            # zpátky a rychleji
motor.run_time(2000, 300, wait=False)       # 2 s, program běží dál
print(motor.position, motor.speed)
if not motor.wait(5000):
    print("motor nestihl dojet")
motor.run(400)                              # dokud nepřijde stop()
motor.stop()
```

- Úhly jsou ve stupních, rychlosti ve stupních za sekundu a časy v milisekundách.
- Pohyby čekají na konec. S `wait=False` program pokračuje hned.
- Parametr `stop` určuje, co motor udělá v cíli: `Stop.COAST` volně doběhne, `Stop.BRAKE` zabrzdí a `Stop.HOLD` drží polohu.
- `Motor(Port.A, reverse=True)` otáčí motorem opačně.

Dva motory najednou:

```python
from ev3core import *

left, right = Motor(Port.B), Motor(Port.C)
left.run_angle(720, wait=False)
right.run_angle(360, wait=False)
wait_all_stopped([left, right])
```

## 3. Robot se dvěma koly

```python
from ev3core import *

robot = DriveBase(Motor(Port.B), Motor(Port.C), wheel_diameter=56, axle_track=114)
robot.straight(300)             # 300 mm rovně
robot.turn(90)                  # na místě doleva
robot.arc(200, 180)             # půlkruh s poloměrem 200 mm
print(robot.distance, robot.angle)
```

`wheel_diameter` je průměr kola a `axle_track` vzdálenost kol, obojí v milimetrech. Když robot ujede málo nebo moc, uprav `wheel_diameter`. Když špatně zatáčí, uprav `axle_track`.

## 4. Senzory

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

| Třída | Hodnoty |
| :--- | :--- |
| `TouchSensor` | `is_pressed` |
| `ColorSensor` | `color`, `reflected`, `ambient`, `rgb` |
| `UltrasonicSensor` | `distance` v milimetrech |
| `GyroSensor` | `angle`, `rate`, `reset()` |
| `InfraredSensor` | `proximity`, `beacon()`, `button()` |
| `LightSensor`, `SoundSensor` (NXT) | `reflected`, `ambient`; `level` |

Senzor se sám přepne do potřebného režimu. Přepnutí trvá asi 0,2 sekundy, proto v rychlé smyčce nestřídej například `color` a `reflected`.

Pro senzory jiných výrobců je obecná třída `Sensor`. `modes` vypíše režimy, `sensor.mode = "NÁZEV"` režim přepne a `value()` nebo `values()` přečte hodnoty.

## 5. Tlačítka, světla, zvuk a displej

```python
from ev3core import *

x = 80
while True:
    Display.clear()
    Display.circle(x, 60, 10, fill=True)
    Display.text(0, 0, "Back = konec")
    Display.update()                        # teprve teď je obraz vidět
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

`Sound.play_file("/home/root/ahoj.wav")` přehraje WAV nebo RSF. S `wait=False` hraje na pozadí.

## 6. Síť a zprávy

```python
from ev3core import *

print(Network.name(), Network.address())
for network in Wifi.scan():
    print(network.name, network.signal)

with Network.connect("ev3.local") as other:
    other.send("jedu")
    print(other.receive(5000))
```

Druhá strana čeká na spojení přes `Network.accept()`. Zpráva je jeden řádek textu. Víc je v [kapitole o síti](./04-sit-bluetooth-a-usb.md).

## 7. Události

`on_stop` a `on_event` zavolají tvoji funkci v jiném vlákně. Chyba ve funkci se vypíše, ale další události chodí dál.

```python
from ev3core import *
import time

def pressed(button, is_down):
    if is_down:
        Sound.beep()

Buttons.on_event(pressed)
time.sleep(10)
```

## 8. Chyby

Když něco nejde, vznikne `OSError` a řekne proč:

```python
from ev3core import *

try:
    motor = Motor(Port.D)
except OSError as error:
    print(error)                            # motor D is not connected
```

Odpojený motor nebo senzor zase funguje, když ho zapojíš zpátky. Program se nemusí spouštět znovu.

## 9. Rychlost

Samotnou práci dělá knihovna v C++. Python jí jen předá příkaz, takže motory jezdí stejně přesně jako z C++.

- Úsporné čekání je `wait()`, `Buttons.wait()` nebo `time.sleep()`. Prázdná smyčka vytíží celý procesor.
- Do `Display` nakresli celý obraz a `update()` zavolej jednou.
- Kratší programy spouštěj v MicroPythonu, startuje mnohem rychleji.

## 10. Ukázky

Jsou v menu ve složce `Samples > python`, zdrojové kódy v `system/python_samples`.

| Ukázka | Co ukazuje |
| :--- | :--- |
| `hello`, `bouncing_ball`, `piano` | displej, světla, zvuk a tlačítka |
| `motor`, `drive_square` | motory a podvozek |
| `sensors` | všechny zapojené senzory |
| `avoid_obstacles`, `follow_line`, `remote_control` | celé roboty |
| `network`, `messages` | síť |

V Pythonu na kostce chybí moduly `dbm`, `pydoc` a seznam certifikátů pro HTTPS.
