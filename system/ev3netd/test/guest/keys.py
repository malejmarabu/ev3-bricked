"""Presses the buttons of the brick and takes pictures of the screen."""
import base64, fcntl, os, struct, time, zlib

UP, DOWN, LEFT, RIGHT, ENTER, BACK = 103, 108, 105, 106, 28, 14
for e in os.listdir("/dev/input"):
    if e.startswith("event"):
        os.remove("/dev/input/" + e)
ui = os.open("/dev/uinput", os.O_WRONLY)
fcntl.ioctl(ui, 0x40045564, 1)  # UI_SET_EVBIT, EV_KEY
for k in (UP, DOWN, LEFT, RIGHT, ENTER, BACK):
    fcntl.ioctl(ui, 0x40045565, k)
os.write(ui, struct.pack("80sHHHHi", b"EV3 buttons", 0x19, 1, 1, 1, 0) + bytes(4 * 64 * 4))
fcntl.ioctl(ui, 0x5501)
time.sleep(1)


def event(t, code, value):
    os.write(ui, struct.pack("llHHi", 0, 0, t, code, value))


def press(*keys, hold=0.06):
    for k in keys:
        event(1, k, 1); event(0, 0, 0)
        time.sleep(hold)
        event(1, k, 0); event(0, 0, 0)
        time.sleep(0.12)


def screen():
    with open("/dev/fb0", "rb") as f:
        return f.read(178 * 128 * 4)


def shot(name):
    time.sleep(0.5)
    print("SHOT", name, base64.b64encode(zlib.compress(screen())).decode(), flush=True)


ROWS = ["1234567890", "qwertyuiop", "asdfghjkl-", "\0zxcvbnm_."]


def write(text):
    """With the keyboard on the screen, which starts at q."""
    row = column = None
    row, column = 1, 0
    for c in text:
        r = next(i for i, keys in enumerate(ROWS) if c in keys)
        col = ROWS[r].index(c)
        press(*[DOWN if r > row else UP] * abs(r - row), *[RIGHT if col > column else LEFT] * abs(col - column), ENTER)
        row, column = r, col
    # OK is the last one of the bottom row
    press(*[DOWN] * (4 - row))
    press(*[RIGHT] * (3 - min(column, 3)), ENTER)
