"""Changes the Bluetooth name in the menu from Kost to Kostka. Then it answers the question of the menu "Pair with ...?": the first time no, then yes."""
import subprocess, time
from keys import *

menu = subprocess.Popen(["ev3menu"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(3)
press(DOWN, DOWN, DOWN, ENTER, DOWN, ENTER)
time.sleep(1.5)
press(UP, UP, ENTER)  # the last but one
shot("51-bt-name")
write("ka")
time.sleep(1.5)
shot("52-bt-saved")
press(BACK, BACK)
asked = 0
while True:
    status = dict(l.split("\t", 1) for l in subprocess.run(["ev3net"], capture_output=True, text=True).stdout.splitlines() if "\t" in l)
    if status.get("bt.request"):
        asked += 1
        print(f"      request {asked} from '{status['bt.request']}', code {status['bt.code']}", flush=True)
        time.sleep(1.5)
        shot(f"50-pairing-{asked}")
        press(RIGHT, ENTER) if asked == 1 else press(ENTER)
        time.sleep(1)
    time.sleep(0.3)
