"""An animation that shows how fast the screen is. Back ends it."""
from ev3core import *
import time

x, y, dx, dy, radius = 40, 30, 3, 2, 8
frames, start = 0, time.time()
while not Buttons.is_pressed(Button.BACK):
    x, y = x + dx, y + dy
    if x < radius or x > Display.WIDTH - radius:
        dx = -dx
    if y < radius or y > Display.HEIGHT - radius:
        dy = -dy
    Display.clear()
    Display.circle(x, y, radius, fill=True)
    Display.update()
    frames += 1
    time.sleep(0.02)
print("%.0f pictures per second" % (frames / (time.time() - start)))
