"""Receives messages from a computer or another brick and answers them.

On a computer:  ncat ev3.local 5000
On a brick:     Network.connect("ev3.local").send("Hello")
"""
from ev3core import *

print("Waiting at %s.local" % Network.name())
print("port %d, end with Back" % Network.PORT)
while not Buttons.is_pressed(Button.BACK):
    other = Network.accept(timeout_ms=200)
    if not other:
        continue
    print(">", other.address)
    try:
        while not Buttons.is_pressed(Button.BACK):
            text = other.receive(200)
            if text is not None:
                print(text)
                Sound.beep()
                other.send("I have got: " + text)
    except OSError as end:
        print("<", end)
    other.close()
