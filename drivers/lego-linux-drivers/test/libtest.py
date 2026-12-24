# SPDX-License-Identifier: GPL-2.0-only
# Uses the simulated peripherals through ev3core (python3 and micropython).
import sys
import time
import _ev3
from ev3core import (Battery, Buttons, Display, LedColor, Leds, Motor, Network, Port, Sensor, Stop,
                     TouchSensor, find_sensor, wait_all_stopped)

MOCK = "/sys/devices/platform/mock-ev3/"
failures = 0


def check(ok, text):
    global failures
    print("PASS" if ok else "FAIL", sys.implementation.name, text)
    failures += not ok


def mock(name, value):
    with open(MOCK + name, "w") as f:
        f.write(value)


def wait_for(condition):
    for _ in range(100):
        if condition():
            return True
        time.sleep(0.05)
    return False


def cpu_ms():
    with open("/proc/self/stat") as f:
        s = f.read().split(")")[1].split()
    return (int(s[11]) + int(s[12])) * 10


def rss_kb():
    with open("/proc/self/status") as f:
        for line in f:
            if line.startswith("VmRSS"):
                return int(line.split()[1])


try:
    Motor(Port.D)
    check(False, "a missing motor must be reported")
except OSError as e:
    check("motor D is not connected" in str(e), "missing motor: %s" % e)
try:
    Sensor(Port.S3).value()
    check(False, "a missing sensor must be reported")
except OSError as e:
    check("sensor 3 is not connected" in str(e), "missing sensor: %s" % e)

mock("adc_mv", "2 500")
mock("adc_mv", "1 0")
mock("adc_mv", "0 417")
check(wait_for(lambda: _ev3.motor_connected(Port.A)), "motor connected")
motor = Motor(Port.A)
check(wait_for(lambda: _ev3.sensor_connected(Port.S1)), "touch sensor connected")
touch = TouchSensor(Port.S1)
check(find_sensor(TouchSensor).port == Port.S1, "find_sensor")
check(touch.is_pressed is False, "not pressed")
for kind, port, name in ((Motor, Port.C, "motor C"), (TouchSensor, Port.S2, "sensor 2")):
    try:
        kind(port)
        check(False, "%s is missing while another one is connected" % name)
    except OSError as e:
        check(name in str(e), "another one is connected: %s" % e)
mock("adc_mv", "1 4000")
check(wait_for(lambda: touch.is_pressed), "pressed")

start = motor.position
motor.run_angle(360, 500, wait=False)
t = time.time()
check(motor.wait(5000), "wait for 360 degrees: %d ms" % ((time.time() - t) * 1000))
time.sleep(0.3)
check(abs(motor.position - start - 360) <= 5, "moved by %d" % (motor.position - start))

motor.run_time(2000, 300, wait=False)
c, t = cpu_ms(), time.time()
check(not motor.wait(200), "timeout of wait() after %d ms" % ((time.time() - t) * 1000))
check(motor.wait(), "motor stopped after %d ms" % ((time.time() - t) * 1000))
print("INFO", sys.implementation.name, "cpu time while waiting for 2 s:", cpu_ms() - c, "ms, memory:", rss_kb(), "kB")

stopped = []


def on_stop(position):
    stopped.append(position)
    if len(stopped) == 1:
        raise ValueError("an error in a callback must not end the thread")


motor.on_stop(on_stop)
time.sleep(0.2)
for _ in range(3):
    motor.run_time(100, 300)
check(wait_for(lambda: len(stopped) == 3), "on_stop callback: %s" % stopped)
motor.run_time(300, 300, wait=False)
check(not wait_all_stopped([motor], 50) and wait_all_stopped([motor]), "wait_all_stopped")
check(motor.name.startswith("lego-") and motor.is_holding is False, motor.name)
reverse = Motor(Port.A, reverse=True)
start = reverse.position
reverse.run_angle(90)
check(abs(reverse.position - start - 90) <= 5, "reverse")
Motor(Port.A)

Leds.set(LedColor.ORANGE)
Leds.off()
Display.clear()
Display.text(0, 0, "Dobr\u00fd den")
Display.bitmap(0, 10, 10, 1, b"\xff\x03")
Display.update()
check(Buttons.pressed() == [] and Buttons.wait(20) is None, "no button is pressed")
check(Battery.voltage_mv() >= 0 and Battery.is_rechargeable() in (True, False), "battery %d mV" % Battery.voltage_mv())
check(touch.mode in touch.modes and touch.units == "" and touch.float_value() == touch.value(), "modes %s" % touch.modes)
for wrong in (lambda: touch.value(8), lambda: motor.stop(7), lambda: _ev3.motor_run(1, 100), lambda: _ev3.drive_stop(9, 1)):
    try:
        wrong()
        check(False, "a wrong number must be reported")
    except OSError as e:
        check(str(e) != "", "wrong number: %s" % e)

start = motor.position
motor.run_angle(90.0, 99999)
time.sleep(0.3)
check(abs(motor.position - start - 90) <= 5, "moved by %d" % (motor.position - start))
try:
    _ev3.drive_create(Port.A, Port.D, 56, 114)
    check(False, "a drive without a motor must be reported")
except OSError as e:
    check("motor D" in str(e), "drive: %s" % e)

check(Network.accept(5001, 1) is None, "nobody connects")
with Network.connect("127.0.0.1", 5001) as there:
    here = Network.accept(5001, 1000)
    there.send("\u017elu\u0165ou\u010dk\u00fd")
    there.send("")
    check(here.receive(1000) == "\u017elu\u0165ou\u010dk\u00fd" and here.receive(1000) == "" and here.receive(20) is None,
          "messages from %s" % here.address)
try:
    here.receive(1000)
    check(False, "the end of a connection must be reported")
except OSError as e:
    check(not here.is_open, "connection: %s" % e)
try:
    Network.connect("127.0.0.1", 5999)
    check(False, "a missing server must be reported")
except OSError as e:
    check(True, "connect: %s" % e)

for name, read in (("position", lambda: motor.position), ("touch", lambda: touch.is_pressed)):
    t = time.time()
    for _ in range(500):
        read()
    print("INFO", sys.implementation.name, "%s: %d us" % (name, (time.time() - t) * 2000))

mock("adc_mv", "2 2500")
mock("adc_mv", "0 5000")
mock("adc_mv", "1 0")
print("RESULT", failures, "failures")
sys.exit(1 if failures else 0)
