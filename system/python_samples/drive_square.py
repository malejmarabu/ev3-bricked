"""Drives a square. Motors in B (left) and C (right)."""
from ev3core import *

robot = DriveBase(Motor(Port.B), Motor(Port.C), wheel_diameter=56, axle_track=120)
for side in range(4):
    print("Side", side + 1)
    robot.straight(300, speed=200)
    robot.turn(90, turn_rate=90)
print("Driven", round(robot.distance), "mm")
