"""Uses the menu like a person: presses buttons and looks at the screen."""
import json, os, subprocess, sys, time
from keys import *

fails = 0


def check(ok, text, detail=""):
    global fails
    fails += not ok
    print(("ok    " if ok else "FAIL  ") + text + ("" if ok else f": {detail}"), flush=True)


def net(*words):
    return subprocess.run(["ev3net", *words], capture_output=True, text=True)


def field(key):
    return dict(l.split("\t", 1) for l in net("status").stdout.splitlines() if "\t" in l).get(key)


def wait(text, condition, seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        if condition():
            return check(True, text)
        time.sleep(0.25)
    check(False, text, "timeout")


def home():
    press(BACK, BACK, BACK, BACK, BACK, BACK)
    press(BACK) if power_dialog() else None


def power_dialog():
    return False


menu = subprocess.Popen(["ev3menu"], stdout=open("/tmp/menu.log", "w"), stderr=subprocess.STDOUT)
wait("the menu draws", lambda: len(set(screen()[::4])) > 1)
time.sleep(2)
shot("01-home")
press(DOWN, DOWN, DOWN, ENTER)
shot("02-network")
press(ENTER)
time.sleep(5)
shot("03-wifi")
press(DOWN, ENTER)
shot("04-password")
write("spatneheslo")
shot("05-connecting")
time.sleep(12)
shot("06-wrong-password")
press(ENTER)  # closes the message, the password can be corrected
press(BACK, ENTER)
write("tajneheslo")
wait("connects to the Wi-Fi", lambda: field("wifi.state") == "connected", 25)
time.sleep(1.5)
shot("07-connected")
time.sleep(3)
press(ENTER)
shot("08-detail")
press(BACK, BACK, DOWN, ENTER)
time.sleep(1)
shot("09-bluetooth")
press(BACK, DOWN, ENTER)
shot("10-usb")
press(DOWN, RIGHT)
time.sleep(1)
shot("11-usb-mode")
press(BACK, DOWN, ENTER)
shot("12-remote")
press(DOWN, ENTER)
write("robot55")
wait("the password starts SSH", lambda: field("ssh.running") == "1")
shot("13-ssh")
press(BACK, DOWN, ENTER)
shot("14-ip")
press(DOWN, DOWN, RIGHT)
shot("15-static")
press(BACK, DOWN, DOWN, ENTER)
time.sleep(1)
shot("16-interfaces")
press(BACK, BACK)

press(UP, UP, UP, ENTER)
shot("20-programs")
press(ENTER)
time.sleep(5)
shot("21-hello")
press(BACK, DOWN, ENTER)
time.sleep(2)
running = lambda: subprocess.run(["pidof", "-x", "stubborn.sh"], capture_output=True).stdout or \
    b"stubborn" in b"".join(open(f"/proc/{p}/cmdline", "rb").read() for p in os.listdir("/proc") if p.isdigit() and os.path.exists(f"/proc/{p}/cmdline"))
check(running(), "the program runs", "it does not")
press(BACK)
shot("22-hold")
press(BACK, hold=3.6)
time.sleep(0.5)
check(not running(), "holding Back ends any program", "still runs")
shot("23-stopped")
press(DOWN, ENTER)
shot("24-samples")
press(BACK, BACK)

# a computer starts a program
def ev3(*words, **options):
    return subprocess.Popen(["python3", "-m", "ev3tool", *words], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd="/tmp",
                            env={**os.environ, "PYTHONPATH": "/nettest", "EV3_HOME": "/tmp/ev3home", "EV3_ADDRESS": "usb=127.0.0.1:3018"})


link = subprocess.Popen(["ev3link"], env={**os.environ, "EV3LINK_INTERFACE": "lo"}, stderr=open("/tmp/link.log", "w"))
open("/tmp/remote.py", "w").write("import time\nprint('from the computer', flush=True)\nwhile 1: time.sleep(1)\n")
r = ev3("run", "remote.py")
wait("the computer starts a program", lambda: os.path.exists("/run/ev3/program"), 60)
time.sleep(4)
shot("25-remote")
s = json.loads(ev3("screen", "--json").communicate()[0])
now = screen()
check(all((now[4 * (178 * y + x) + 1] < 128) == bool(int(s["data"][2 * (23 * y + x // 8):][:2], 16) & 0x80 >> x % 8) for y in range(20, 128) for x in range(178)), "the computer sees the display")
press(BACK, hold=3.6)
out = r.communicate(timeout=20)[0]
check("from the computer" in out and r.returncode > 128, "Back on the brick ends it", (r.returncode, out))
time.sleep(0.5)
shot("26-remote-stopped")
open("/tmp/short.py", "w").write("print('done quickly')\nraise SystemExit(5)\n")
r = ev3("run", "short.py")
out = r.communicate(timeout=60)[0]
time.sleep(1)
shot("27-remote-ended")
check(r.returncode == 5, "a short program", out)
check(ev3("key", "back").wait(30) == 0, "a button that is pressed by the computer")
time.sleep(1)
shot("28-after-key")
ev3("quit").wait()
link.terminate()

press(DOWN, ENTER)
shot("30-files")
press(BACK, DOWN, DOWN, DOWN, DOWN, ENTER)
shot("40-settings")
press(BACK, BACK)
shot("41-power")
check(menu.poll() is None, "the menu still runs", menu.poll())
ticks = lambda: sum(map(int, open(f"/proc/{menu.pid}/stat").read().rsplit(")", 1)[1].split()[11:13]))
press(BACK)
t = ticks(); time.sleep(10)
print(f"      idle menu: {ticks() - t} ms of 10 s x10,", *[l.split(None, 1)[1].strip() for l in open(f"/proc/{menu.pid}/status") if l.startswith("VmRSS")])
menu.terminate()
check(menu.wait(5) == 0, "clean end", menu.returncode)
print(open("/tmp/menu.log").read())
sys.exit(min(fails, 100))
