"""The smallest program: text, sound and lights. Press any button to end it."""
from ev3core import *

Display.clear()
Display.text(40, 50, "Hello, EV3!")
Display.rect(30, 40, 118, 28)
Display.update()
Leds.set(LedColor.ORANGE)
Sound.beep()
Buttons.wait()
Leds.set(LedColor.GREEN)
