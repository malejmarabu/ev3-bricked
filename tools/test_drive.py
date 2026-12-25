"""Tests driving from a phone: ev3link with simulated motors.

usage: test_drive.py <ev3link for this computer with EV3_SYS_CLASS>
"""
import json
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import time

root = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(root / "ev3"))
tmp = pathlib.Path(tempfile.mkdtemp())
os.environ["EV3_HOME"] = str(tmp / "home")
from ev3tool import find, link  # noqa: E402

for d in ("run", "programs", "home"):
    (tmp / d).mkdir()
PORT = 25017
env = {**os.environ, "EV3LINK_RUN": str(tmp / "run"), "EV3LINK_KEYS": str(tmp / "keys"), "EV3LINK_HOME": str(tmp / "programs"),
       "EV3LINK_INTERFACE": "lo", "EV3LINK_PORT": str(PORT), "EV3LINK_FB": str(tmp / "fb"), "EV3_SYS": str(tmp / "sys")}
(tmp / "fb").write_bytes(b"\xff" * (178 * 128 * 4))
simulation = subprocess.Popen([sys.executable, root / "motors.py", tmp / "sys"], stdout=subprocess.PIPE)
simulation.stdout.readline()
server = subprocess.Popen([os.path.abspath(sys.argv[1])], env=env, stderr=open(tmp / "link.log", "w"))
time.sleep(0.5)
fails = 0
COAST, BRAKE, HOLD, POWER, SPEED, POSITION, FREE = 0, 1, 2, 3, 4, 5, 255


def check(ok, text, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + text + ("" if ok else f": {detail}"), flush=True)
    fails += not ok


def value(motor, name):
    path = tmp / "sys" / "tacho-motor" / f"motor{motor}" / name
    end = time.monotonic() + 1
    while time.monotonic() < end:
        text = path.read_text().split("\n")[0]
        if text:
            return text
        time.sleep(0.001)
    raise AssertionError(f"simulated motor attribute stayed empty: {path.name}")


class Driver:
    def __init__(self, connection, *words):
        self.stream, self.number = connection.open("drive", *words), 0
        self.values = None
        self.next()

    def next(self, timeout=3):
        kind, data = self.stream.inbox.get(timeout=timeout)
        if kind == b"R":
            raise link.LinkError(data.decode())
        if len(data) > 2:
            self.values = [struct.unpack_from(">Bih", data, 2 + 7 * i) for i in range(4)]
        return int.from_bytes(data[:2], "big")

    def send(self, *motors):
        self.number += 1
        motors += ((FREE, 0, 0),) * (4 - len(motors))
        self.stream.send(struct.pack(">H", self.number) + b"".join(struct.pack(">BhB", *m) for m in motors))

    def go(self, seconds, *motors):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.send(*motors)
            while self.next() != self.number:
                pass
            time.sleep(0.02)

    def wait_for_values(self, condition, timeout=1):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if self.values and condition(self.values):
                break
            time.sleep(0.01)
        return self.values


def refused(f):
    try:
        f()
    except link.LinkError as e:
        return str(e)
    return ""


try:
    a = find.connect("usb", f"127.0.0.1:{PORT + 1}")
    d = Driver(a, 500)
    d.go(0.5, (POWER, 600, 0), (SPEED, -500, 5))
    check(value(0, "duty_cycle_sp") == "60" and int(value(0, "speed")) > 500, "power", d.values)
    check(value(1, "speed_sp") == "-525" and int(value(1, "speed")) < -400, "speed", d.values)
    values = d.wait_for_values(lambda v: v[0][1] > 100 and v[1][1] < -50)
    check(values and values[0][0] & 1 and values[0][1] > 100 and values[1][1] < -50 and not values[3][0], "values of the motors", values)

    # as fast as it goes, the last frame wins
    started = time.monotonic()
    for i in range(300):
        d.send((POWER, i, 0))
    while d.next() != d.number:
        pass
    check(value(0, "duty_cycle_sp") == "29", "many frames at once, the last one is used", value(0, "duty_cycle_sp"))
    worst = {}
    for words in (("tone", 440, 200), ("led", "green"), ("play", "none.wav"), ("quiet",)):
        slow = 0
        for i in range(40):
            started = time.perf_counter()
            a.open(*words)
            d.send((POWER, i, 0))
            while d.next() != d.number:
                pass
            slow = max(slow, (time.perf_counter() - started) * 1000)
        worst[words[0]] = round(slow, 1)
    print("      longest answer with a sound or a light:", worst)
    check(max(worst.values()) < 60, "sounds and lights do not hold the driving", worst)
    times = []
    for i in range(200):
        started = time.perf_counter()
        d.send((POWER, i, 0))
        d.next()
        times.append((time.perf_counter() - started) * 1000)
        time.sleep(0.002)
    times.sort()
    check(times[100] < 5, f"the answer comes in {times[100]:.2f} ms (99 %: {times[197]:.2f} ms)", times[100])

    # steering
    a.request("zero", "C", 0)
    d.go(0.7, (POWER, 0, 0), (FREE, 0, 0), (POSITION, 45, 60))
    values = d.wait_for_values(lambda v: abs(v[2][1] - 45) <= 2)
    check(values and abs(values[2][1] - 45) <= 2, "steering", values)
    a.request("zero", "C", 5)
    d.go(0.2, (POWER, 0, 0))
    values = d.wait_for_values(lambda v: abs(v[2][1] - 5) <= 2)
    check(values and abs(values[2][1] - 5) <= 2, "another middle", values)
    a.request("turn", "B", 90, 50)
    before = int(value(1, "position"))
    d.go(0.8, (POWER, 300, 0))
    check(abs(int(value(1, "position")) - before - 90) < 12, "one movement of a motor that is not driven", int(value(1, "position")) - before)

    # silence
    d.go(0.2, (POWER, 700, 0), (FREE, 0, 0), (POSITION, 20, 60))
    end = time.monotonic() + 2
    speed = value(0, "speed")
    stop_action = value(0, "stop_action")
    while time.monotonic() < end and (stop_action != "brake" or abs(int(speed)) >= 20):
        time.sleep(0.01)
        speed = value(0, "speed")
        stop_action = value(0, "stop_action")
    check(stop_action == "brake" and abs(int(speed)) < 20, "the wheels stop when the phone is silent", speed)
    d.go(0.3, (POWER, 700, 0))
    for _ in range(100):
        speed = value(0, "speed")
        if speed and int(speed) > 500:
            break
        time.sleep(0.01)
    check(speed and int(speed) > 500, "goes on when it is back", speed)

    b = find.connect("usb", f"127.0.0.1:{PORT + 1}")
    check("is driving" in refused(lambda: Driver(b, 500)), "only one phone drives")
    a.close()
    end = time.monotonic() + 1
    speed = value(0, "speed")
    while time.monotonic() < end and abs(int(speed)) >= 20:
        time.sleep(0.01)
        speed = value(0, "speed")
    check(abs(int(speed)) < 20, "the motors stop at once when the connection is lost", speed)
    d = Driver(b, 500)
    d.go(0.2, (POWER, 700, 0))
    d.stream.end()
    try:
        d.stream.read()
    except link.LinkError as e:
        check(False, "end", e)
    time.sleep(0.3)
    check(abs(int(value(0, "speed"))) < 20, "the end stops the motors", value(0, "speed"))

    # programs
    (tmp / "programs" / "p.sh").write_text("sleep 1\n")
    r = b.open("run", "p.sh")
    time.sleep(0.4)
    check("p.sh is running" in refused(lambda: Driver(b, 500)), "a program has the motors")
    d = Driver(b, 500, "together")
    d.go(1.2, (POWER, 500, 0))
    check(int(value(0, "speed")) > 400, "together with a program, also after its end", value(0, "speed"))
    r.read()
    d.stream.cancel()
    refused(d.stream.read)
    d = Driver(b, 500)
    r = b.open("run", "p.sh")
    check("p.sh is running" in refused(lambda: d.go(1, (POWER, 500, 0))), "a program takes the motors")
    r.read()
    d = Driver(b, 500)
    d.stream.send(b"x")
    check("wrong frame" in refused(lambda: d.next()), "a wrong frame")

    # the rest
    m = b.open("mirror", 50)
    first = m.inbox.get(timeout=2)[1]
    time.sleep(0.3)
    quiet = m.inbox.empty()
    (tmp / "fb").write_bytes(b"\0" * (178 * 128 * 4))
    second = m.inbox.get(timeout=2)[1]
    check(len(first) == 2944 and quiet and first != second, "the display is sent only when it changes")
    check("green" in refused(lambda: b.request("led", "pink")) and not refused(lambda: b.request("led", "green")), "lights")
    check(refused(lambda: b.request("play", "none.wav")) and refused(lambda: b.request("turn", "D", 9, 9)) and refused(lambda: b.request("zero", "x")), "wrong requests")
    b.request("tone", 440, 20)
    b.request("quiet")
    s = b.open("watch", 100)
    state = json.loads(s.inbox.get(timeout=2)[1])
    check(state["motors"][0]["name"] and state["sensors"][3]["name"], "state", state)
    b.close()
    check(server.poll() is None, "ev3link still runs")
finally:
    server.terminate()
    server.wait(5)
    simulation.kill()
log = (tmp / "link.log").read_text()
check("runtime error" not in log and "Sanitizer" not in log, "sanitizers", log)
print(f"RESULT {fails} failures")
sys.exit(bool(fails))
