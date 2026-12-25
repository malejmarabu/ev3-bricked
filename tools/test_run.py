"""Tests how programs run from a computer: the console, lost connections, more scripts and files with data. Without a brick.

usage: test_run.py <ev3link for this computer> <ev3.pyz>
"""
import atexit
import json
import os
import pathlib
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

link, tool = map(os.path.abspath, sys.argv[1:3])
tmp = pathlib.Path(tempfile.mkdtemp())
for d in ("run", "programs", "home", "src"):
    (tmp / d).mkdir()
port = 26017
env = {**os.environ, "EV3LINK_RUN": str(tmp / "run"), "EV3LINK_KEYS": str(tmp / "keys"), "EV3LINK_HOME": str(tmp / "programs"), "EV3LINK_INTERFACE": "lo",
       "EV3LINK_PORT": str(port), "EV3LINK_FB": str(tmp / "fb"), "EV3_HOME": str(tmp / "home"), "EV3_ADDRESS": f"usb=127.0.0.1:{port + 5}"}
src, programs = tmp / "src", tmp / "programs"
fails = 0


def check(ok, text, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + text + ("" if ok else f": {detail}"), flush=True)
    fails += not ok


class Cable:
    """Between the computer and the brick. It can be pulled out, or stop to carry anything like a radio that is too far."""

    def __init__(self):
        self.on, self.silent, self.pairs = True, False, []
        self.server = socket.create_server(("127.0.0.1", port + 5))
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            a, _ = self.server.accept()
            try:
                if not self.on or self.silent:
                    raise OSError
                b = socket.create_connection(("127.0.0.1", port + 1), 2)
                b.settimeout(None)
            except OSError:
                a.close()
                continue
            for s in (a, b):  # as little as Bluetooth keeps
                s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
            self.pairs.append((a, b))
            for x, y in ((a, b), (b, a)):
                threading.Thread(target=self.carry, args=(x, y), daemon=True).start()

    def carry(self, a, b):
        try:
            while data := a.recv(4096):
                while self.silent:
                    time.sleep(0.05)
                b.sendall(data)
        except OSError:
            pass
        for s in (a, b):
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def pull(self):
        self.on = False
        for pair in self.pairs:
            for s in pair:
                try:
                    s.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
        self.pairs.clear()

    def plug(self):
        self.on = True


def ev3(*args, stdin=None, timeout=40):
    return subprocess.run([sys.executable, tool, *map(str, args)], capture_output=True, input=stdin, env=env, timeout=timeout, cwd=src,
                          stdin=None if stdin is not None else subprocess.DEVNULL)


class Run:
    """ev3 run with its output while it runs"""

    def __init__(self, *args):
        self.process = subprocess.Popen([sys.executable, tool, *args], env=env, cwd=src, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.out, self.err = b"", b""
        self.readers = [threading.Thread(target=self.read, args=(n,), daemon=True) for n in ("out", "err")]
        for t in self.readers:
            t.start()

    def read(self, name):
        pipe = self.process.stdout if name == "out" else self.process.stderr
        while data := os.read(pipe.fileno(), 65536):
            setattr(self, name, getattr(self, name) + data)

    def until(self, text, name="out", seconds=20):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if text in getattr(self, name):
                return True
            time.sleep(0.02)
        return False

    def write(self, data):
        self.process.stdin.write(data)
        self.process.stdin.flush()

    def end(self, seconds=30):
        try:
            code = self.process.wait(seconds)
        except subprocess.TimeoutExpired:
            self.process.kill()
            code = None
        for t in self.readers:
            t.join(5)
        return code


def start_link():
    return subprocess.Popen([link], env=env, stderr=open(tmp / "link.log", "a"))


@atexit.register
def clean():
    ev3("quit")
    server.kill()
    shutil.rmtree(tmp, ignore_errors=True)


cable = Cable()
server = start_link()
time.sleep(0.5)

# ---- the console
(src / "ask.c").write_text('#include <stdio.h>\n#include <string.h>\n#include <unistd.h>\nint main(void) { char a[50]; printf("line\\n"); usleep(700000); printf("name: "); '
                           'if (scanf("%49s", a) != 1) return 1; printf("hello %s %d\\n", a, isatty(0)); while (fgets(a, 50, stdin)) if (a[1]) printf("got %s", a); return 4; }\n')
subprocess.run(["gcc", "-o", src / "ask", src / "ask.c"], check=True)
ev3("push", "ask", "ask")
r = Run("start", "--console", "dumb", "ask")
check(r.until(b"line\n") and b"name" not in r.out, "a line from C is shown at once", r.out)
check(r.until(b"name: "), "a question without the end of the line too", r.out)
r.write("Žofka\n".encode())
check(r.until("hello Žofka 1\n".encode()), "the answer", r.out)
r.write(b"more\n")
r.process.stdin.close()
check(r.end() == 4 and r.out.endswith(b"got more\n") and b"\r" not in r.out and r.out.count(b"more") == 1, "the end of the input, nothing is repeated", r.out)
r = ev3("start", "ask", stdin=b"x\n" + b"y" * 40 + b"\n")
check(r.returncode == 4 and b"hello x 0\ngot yyy" in r.stdout, "input from a file is not a terminal", r)

# ---- more scripts without a project
robot = src / "robot"
(robot / "parts").mkdir(parents=True)
(robot / "robot.py").write_text("import json, helper\nfrom parts.arm import up\nprint(helper.value, up(), json.load(open('settings.json')))\n"
                                "import os\nos.makedirs('logs', exist_ok=True)\nopen('logs/run.csv', 'a').write('1;2\\n')\nopen('best.txt', 'w').write('7')\n")
(robot / "helper.py").write_text("import deep\nvalue = deep.value\n")
(robot / "deep.py").write_text("value = 5\n")
(robot / "parts/__init__.py").write_text("")
(robot / "parts/arm.py").write_text("from . import joint\ndef up(): return joint.name\n")
(robot / "parts/joint.py").write_text("name = 'joint'\n")
(robot / "settings.json").write_text('{"a": 1}')
(robot / "other.py").write_text("no")
report = tmp / "report.json"
r = ev3("run", "--report", report, "robot/robot.py")
check(r.stdout == b"5 joint {'a': 1}\n", "modules, a package and a file are found and sent", r)
check(not (programs / "robot/other.py").exists(), "a script that is not used stays here")
files = json.loads(report.read_text())
check(files["files"] == ["robot/best.txt", "robot/logs/run.csv"] and files["code"] == 0, "files that the program has written", files)
r = ev3("get", "robot", robot / "ev3-data")
check((robot / "ev3-data/logs/run.csv").read_text() == "1;2\n" and (robot / "ev3-data/best.txt").read_text() == "7", "a folder is downloaded", r)
r = ev3("run", "--report", report, "robot/robot.py")
data = programs / "robot/logs/run.csv"
expected = b"1;2\n1;2\n"
end = time.monotonic() + 1
while time.monotonic() < end and (not data.exists() or data.read_bytes() != expected):
    time.sleep(0.01)
check(data.exists() and data.read_bytes() == expected and json.loads(report.read_text())["files"] == ["robot/best.txt", "robot/logs/run.csv"],
      "the data stay for the next start", (r, report.read_text()))
(src / "alone.py").write_text("print(1)\n")
ev3("run", "alone.py")
check((programs / "alone.py").exists(), "one script stays without a folder")
ev3("rm", "robot")
check(not (programs / "robot").exists(), "a program with all its files is deleted")

# ---- the connection is lost
(src / "count.py").write_text("import time\nfor i in range(120):\n    print(i, flush=True)\n    time.sleep(0.05)\nprint(input())\nraise SystemExit(9)\n")
r = Run("run", "count.py")
check(r.until(b"10\n"), "a program counts", r.out)
cable.pull()
check(r.until(b"Looking for the brick", "err"), "the lost connection is said", r.err)
r.write(b"written while it was away\n")
time.sleep(1.5)
cable.plug()
code = r.end()
numbers = [int(x) for x in re.findall(rb"^(\d+)$", r.out, re.M)]
check(code == 9 and numbers == list(range(120)) and b"written while it was away" in r.out and b"connected again" in r.err,
      "the program goes on, no output and no input is missing", (code, numbers, r.err))

(src / "short.py").write_text("import time\nprint('begin', flush=True)\ntime.sleep(2)\nprint('end')\nraise SystemExit(6)\n")
r = Run("run", "short.py")
r.until(b"begin")
cable.pull()
time.sleep(3)
cable.plug()
check(r.end() == 6 and r.out == b"begin\nend\n", "it has ended in the meantime, the rest of the output and the code come", (r.out, r.err))

(src / "loud.py").write_text("import time\nlast, worst, end = time.monotonic(), 0, time.monotonic() + 8\nwhile time.monotonic() < end:\n    print('x' * 1000)\n"
                             "    now = time.monotonic()\n    worst, last = max(worst, now - last), now\n    time.sleep(0.0005)\nopen('worst.txt', 'w').write(str(worst))\n")
r = Run("run", "loud.py")
r.until(b"xxx")
cable.silent = True
for _ in range(150):
    if (programs / "worst.txt").exists():
        break
    time.sleep(0.1)
time.sleep(0.2)
worst = float((programs / "worst.txt").read_text() or 99) if (programs / "worst.txt").exists() else 99
check(worst < 3, f"a radio that is too far does not hold a program that writes a lot ({worst:.1f} s)")
cable.pull()
cable.silent = False
cable.plug()
check(r.end() == 0 and b"bytes of the output are lost" in r.out, "what is lost is said", (r.out[-200:], r.err))

(src / "forever.py").write_text("import time\nprint('go', flush=True)\nwhile True:\n    print('answer', input(), flush=True)\n")
r = Run("run", "forever.py")
r.until(b"go")
other = Run("attach")
check(other.until(b"go\n"), "another window shows the running program", (other.out, other.err))
check(r.end() == 125 and b"another place" in r.err, "the first one is told", r.err)
other.write(b"me\n")
check(other.until(b"answer me\n"), "it takes the input", other.out)
check(json.loads(ev3("status", "--json").stdout)["bricks"][0]["connected"], "status")
server.kill()
server.wait()
check(other.until(b"Looking for the brick", "err"), "the brick is switched off", other.err)
time.sleep(0.5)
now = json.loads(ev3("status", "--json", "--wait", "0").stdout)["bricks"]
known = json.loads(ev3("status", "--json", "--all", "--wait", "0").stdout)["bricks"]
check(now == [] and len(known) == 1 and not known[0]["connected"], "a brick that is off is not shown, only with --all", (now, known))
server = start_link()
check(other.end() == 125 and b"does not run any more" in other.err, "after a restart of the brick the program is gone", other.err)
r = ev3("attach")
check(r.returncode == 125 and b"does not run" in r.stderr, "nothing to show", r)

r = Run("run", "forever.py")
r.until(b"go")
r.process.kill()
time.sleep(1)
check(not (tmp / "run/program").exists(), "a killed editor stops the program")
check(server.poll() is None and len(os.listdir(f"/proc/{server.pid}/fd")) < 20, "no descriptors are lost")
server.terminate()
server.wait(5)
log = (tmp / "link.log").read_text()
check("runtime error" not in log and "Sanitizer" not in log, "sanitizers", log[-3000:])
if fails:
    print((tmp / "home/daemon.log").read_text())
print(f"RESULT {fails} failures")
sys.exit(bool(fails))
