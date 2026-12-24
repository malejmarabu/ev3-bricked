"""Prints the address of the brick and the Wi-Fi networks around it."""
from ev3core import *

print("Address:", Network.address() or "none")
try:
    for n in Wifi.scan():
        print("%4d dBm  %s%s" % (n.signal, n.name, " (password)" if n.secured else ""))
except OSError as error:
    print("Wi-Fi:", error)
