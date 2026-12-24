"""Shows the values of all connected sensors. Back ends it."""
from ev3core import *
import time


def describe(port):
    try:
        sensor = Sensor(port)
        return "%s %s" % (sensor.mode[:9], " ".join([str(v) for v in sensor.values()[:3]]))
    except OSError:  # nothing is connected
        return "-"


while not Buttons.is_pressed(Button.BACK):
    Display.clear()
    Display.text(4, 4, "Sensors")
    Display.line(0, 16, 177, 16)
    for port in range(4):
        Display.text(4, 26 + port * 18, "S%d %s" % (port + 1, describe(port)))
    Display.text(4, 112, "Battery %d %%" % Battery.percentage())
    Display.update()
    time.sleep(0.1)
