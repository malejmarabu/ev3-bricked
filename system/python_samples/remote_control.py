"""Drives the robot with the infrared remote control on channel 1. Back ends it.

Motors in B (left) and C (right), the infrared sensor in port 4.
The left buttons move the left wheel, the right ones the right wheel.
"""
from ev3core import *
import time

SPEED = 500
# number of the button: (left wheel, right wheel)
MOVES = {1: (1, 0), 2: (-1, 0), 3: (0, 1), 4: (0, -1), 5: (1, 1), 6: (1, -1), 7: (-1, 1), 8: (-1, -1)}

sensor = InfraredSensor(Port.S4)
motors = Motor(Port.B), Motor(Port.C)
last = None
try:
    while not Buttons.is_pressed(Button.BACK):
        move = MOVES.get(sensor.button(1), (0, 0))
        if move != last:
            for motor, direction in zip(motors, move):
                motor.run(direction * SPEED) if direction else motor.stop()
            last = move
        time.sleep(0.02)
finally:
    for motor in motors:
        motor.stop()
