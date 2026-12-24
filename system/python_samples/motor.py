"""Moves a motor in port A in all the usual ways and prints what it does."""
from ev3core import *
import time

motor = Motor(Port.A)
print("One turn and back")
motor.run_angle(360, speed=500)
motor.run_angle(-360, speed=500)
print("Position", motor.position)

print("Two seconds")
motor.run_time(2000, speed=300)

print("Slow start and stop")
motor.set_ramp(1500, 1500)
motor.run(800)
for i in range(6):
    time.sleep(0.4)
    print("Speed", motor.speed)
motor.stop()
motor.wait()
motor.set_ramp(0, 0)          # back to the best ramp of the motor

print("Without regulation")
motor.run_direct(40)
time.sleep(1)
motor.stop(Stop.COAST)
