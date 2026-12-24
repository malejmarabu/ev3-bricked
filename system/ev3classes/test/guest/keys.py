"""Presses a button of the brick for every line of /tmp/keys (the code of the key)
and plays the other end of the Bluetooth serial line."""
import fcntl, os, struct, threading, time, tty


def echo(line):
    while True:
        os.write(line, os.read(line, 100))


line, program = os.openpty()
tty.setraw(program)
os.symlink(os.ttyname(program), "/run/ev3/serial")
threading.Thread(target=echo, args=(line,), daemon=True).start()

for e in os.listdir("/dev/input"):
    if e.startswith("event"):
        os.remove("/dev/input/" + e)
ui = os.open("/dev/uinput", os.O_WRONLY)
fcntl.ioctl(ui, 0x40045564, 1)
for k in (103, 108, 105, 106, 28, 14):
    fcntl.ioctl(ui, 0x40045565, k)
os.write(ui, struct.pack("80sHHHHi", b"EV3 buttons", 0x19, 1, 1, 1, 0) + bytes(4 * 64 * 4))
fcntl.ioctl(ui, 0x5501)
os.mkfifo("/tmp/keys")
while True:
    with open("/tmp/keys") as f:
        for line in f:
            for value in (1, 0):
                os.write(ui, struct.pack("llHHi", 0, 0, 1, int(line), value) + struct.pack("llHHi", 0, 0, 0, 0, 0))
                time.sleep(0.06)
