"""Drives around and avoids obstacles. Back ends it.

Motors in B (left) and C (right), an ultrasonic or infrared sensor in any port.
"""
from ev3core import *
import random
import time

try:
    ultrasonic = find_sensor(UltrasonicSensor)

    def obstacle():
        return ultrasonic.distance < 250
except OSError:
    infrared = find_sensor(InfraredSensor)

    def obstacle():
        return infrared.proximity < 35

robot = DriveBase(Motor(Port.B), Motor(Port.C), wheel_diameter=56, axle_track=120)
try:
    while not Buttons.is_pressed(Button.BACK):
        if obstacle():
            Leds.set(LedColor.RED)
            robot.straight(-120)
            robot.turn(random.choice([-100, 100]))
            Leds.set(LedColor.GREEN)
        else:
            robot.drive(200)
        time.sleep(0.03)
finally:
    robot.stop()
