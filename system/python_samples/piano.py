"""Every button plays a tone. Back ends it."""
from ev3core import *

TONES = {Button.LEFT: ("C", 262), Button.UP: ("E", 330), Button.ENTER: ("G", 392),
         Button.RIGHT: ("A", 440), Button.DOWN: ("C", 523)}

name = ""
while True:
    Display.clear()
    Display.text(4, 4, "Press the buttons")
    Display.circle(89, 70, 30)
    Display.text(85, 66, name)
    Display.update()
    button = Buttons.wait()
    if button == Button.BACK:
        break
    name, frequency = TONES[button]
    Sound.play_tone(frequency, 300, wait=False)
