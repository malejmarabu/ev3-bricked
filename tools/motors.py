"""Motors and sensors for tests on a computer: files like in /sys/class and a simulation of the motors.

usage: motors.py <folder>
ev3link must be built with -DEV3_SYS_CLASS='(std::string(std::getenv("EV3_SYS"))+"/")'
"""
import pathlib
import sys
import time

STEP = 0.01
SPEED = 1050  # degrees per second


def number(path, other=0):
    try:
        return int(path.read_text().split("\n")[0])
    except (OSError, ValueError):
        return other


class Motor:
    def __init__(self, folder, port):
        self.folder = folder
        folder.mkdir(parents=True, exist_ok=True)
        self.command, self.speed, self.angle, self.shown = "", 0.0, 0.0, 0
        for name, value in {"address": f"ev3-ports:out{port}", "driver_name": "lego-ev3-l-motor", "state": "", "position": "0", "speed": "0",
                            "max_speed": SPEED, "command": "", "stop_action": "coast", "speed_sp": "0", "position_sp": "0", "time_sp": "0",
                            "duty_cycle_sp": "0", "ramp_up_sp": "0", "ramp_down_sp": "0", "polarity": "normal"}.items():
            (folder / name).write_text(f"{value}\n")

    def step(self):
        f = self.folder
        new = (f / "command").read_text().split("\n")[0]
        if new:
            (f / "command").write_text("")
            self.command = new
            if new == "run-to-rel-pos":
                self.goal = self.angle + number(f / "position_sp")
            if new == "reset":
                self.angle = 0.0
        if number(f / "position") != self.shown:  # somebody has written a position
            self.angle = number(f / "position")
        want = 0.0
        if self.command == "run-direct":
            want = SPEED * max(-100, min(100, number(f / "duty_cycle_sp"))) / 100
        elif self.command == "run-forever":
            want = number(f / "speed_sp")
        elif self.command.startswith("run-to"):
            goal = number(f / "position_sp") if self.command == "run-to-abs-pos" else self.goal
            limit = abs(number(f / "speed_sp"))
            want = max(-limit, min(limit, (goal - self.angle) / 0.05))
        self.speed += (want - self.speed) * 0.3
        self.angle += self.speed * STEP
        self.shown = round(self.angle)
        (f / "position").write_text(f"{self.shown}\n")
        (f / "speed").write_text(f"{round(self.speed)}\n")
        (f / "state").write_text("running\n" if abs(want) > 1 else "holding\n" if self.command.startswith("run-to") else "\n")


def sensors(root):
    for i, (port, driver, mode, units, values) in enumerate([(1, "lego-ev3-touch", "TOUCH", "", [0]), (4, "lego-ev3-ir", "IR-PROX", "pct", [57])]):
        f = root / "lego-sensor" / f"sensor{i}"
        f.mkdir(parents=True, exist_ok=True)
        for name, value in {"address": f"ev3-ports:in{port}", "driver_name": driver, "mode": mode, "modes": mode, "units": units, "num_values": len(values), "decimals": 0,
                            "poll_ms": 0, "bin_data_format": "s8", **{f"value{n}": v for n, v in enumerate(values)}}.items():
            (f / name).write_text(f"{value}\n")
        (f / "bin_data").write_bytes(bytes(values).ljust(32, b"\0"))


if __name__ == "__main__":
    root = pathlib.Path(sys.argv[1])
    sensors(root)
    motors = [Motor(root / "tacho-motor" / f"motor{i}", port) for i, port in enumerate("ABC")]
    print("ready", flush=True)
    while True:
        for m in motors:
            m.step()
        time.sleep(STEP)
