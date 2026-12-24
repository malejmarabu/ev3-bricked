"""Follows the left edge of a black line. Back ends it.

Motors in B (left) and C (right), a colour sensor in port 3 looking down.
"""
from ev3core import *
import time

SPEED = 120         # mm per second
KP, KD = 2.2, 0.06  # how strongly it turns back, and how much it calms the turn

light = ColorSensor(Port.S3)
robot = DriveBase(Motor(Port.B), Motor(Port.C), wheel_diameter=56, axle_track=120)


def measure(text):
    print(text, "and press Enter")
    while Buttons.wait() != Button.ENTER:
        pass
    return light.reflected


black = measure("Put the sensor on the line")
white = measure("Put it next to the line")
middle = (black + white) / 2
scale = 50 / max(5, abs(white - black) / 2)
last, before = 0, time.time()
try:
    while not Buttons.is_pressed(Button.BACK):
        error = (light.reflected - middle) * scale
        now = time.time()
        change = (error - last) / max(0.001, now - before)
        # more light means that the robot is too far left, so it turns right
        robot.drive(SPEED, -(KP * error + KD * change))
        last, before = error, now
        time.sleep(0.01)
finally:
    robot.stop()
