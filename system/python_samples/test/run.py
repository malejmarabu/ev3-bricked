"""Runs all the samples with an imaginary brick, in python3 and in micropython.

usage: run.py <directory of ev3core.py> <directory of the samples> [name]...

Every sample has to end by itself after Back is pressed, with the motors stopped.
"""
import sys
import time

sys.path.insert(0, sys.argv[1])


class Brick:
    """Answers all calls of ev3core."""

    def begin(self):
        self.start, self.motors, self.presses = time.time(), {}, 0

    def seconds(self):
        return time.time() - self.start

    def button_get_pressed(self):
        return 32 if self.seconds() > 2 else 0

    def button_wait(self, timeout):
        time.sleep(0.05)
        self.presses += 1
        return 5 if self.presses > 4 else 4

    def sensor_detect_type(self, port):
        return (1, 3, 2, 5)[port]

    def sensor_open(self, port, timeout):
        if port == 1:
            raise OSError(19, "nothing is in S2")
        return True

    def ultrasonic_get_distance(self, port):
        return 100 if int(self.seconds() * 4) % 4 == 0 else 900

    def color_get_reflected(self, port):
        return int(self.seconds() * 100) % 60

    def infrared_get_button(self, port, channel):
        return int(self.seconds() * 5) % 9

    def sensor_get_values(self, port):
        return [1, 2, 3]

    def sensor_get_mode(self, port):
        return "MODE"

    def net_call(self, words):
        return "Home\t-50\t1\t0\t0\n" if words.startswith("wifi") else "net.ip\t10.0.1.1\n"

    def net_accept(self, port, timeout):
        time.sleep(0.2)
        return 1 if self.seconds() > 1 else -1

    def net_wait(self, connection, timeout):
        return self.seconds() > 1.5

    def net_receive(self, connection):
        if self.seconds() > 1.7:
            raise OSError(107, "the other side has closed the connection")
        return "Hello"

    def motor_run(self, port, speed):
        self.motors[port] = speed

    motor_run_direct = motor_run

    def motor_stop(self, port, action):
        self.motors[port] = 0

    def drive_run(self, drive, speed, turn):
        self.motors["drive"] = speed or turn

    def drive_stop(self, drive, action):
        self.motors["drive"] = 0

    def drive_straight(self, drive, *how):
        self.motors["drive"] = 0

    drive_turn = drive_straight

    def motor_wait(self, *how):
        return True

    drive_wait = motor_wait

    def __getattr__(self, name):
        return lambda *values: 1


brick = Brick()
sys.modules["_ev3"] = brick
failures = 0
for name in sys.argv[3:]:
    brick.begin()
    try:
        with open(sys.argv[2] + "/" + name) as f:
            exec(compile(f.read(), name, "exec"), {"__name__": "__main__"})
        ok = not any(brick.motors.values())
        print("ok    " if ok else "FAIL  motors run:", name, "%.1f s" % brick.seconds())
        failures += not ok
    except Exception as error:
        print("FAIL ", name, type(error), error)
        failures += 1
print("RESULT", failures, "failures")
sys.exit(1 if failures else 0)
