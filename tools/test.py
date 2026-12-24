"""Tests ev3link together with the tool ev3 on this computer, without a brick.

usage: test.py <ev3link for this computer> <ev3.pyz>
"""
import atexit
import json
import os
import pathlib
import signal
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
port = 23017
env = {**os.environ, "EV3LINK_RUN": str(tmp / "run"), "EV3LINK_KEYS": str(tmp / "keys"), "EV3LINK_HOME": str(tmp / "programs"),
       "EV3LINK_INTERFACE": "lo", "EV3LINK_PORT": str(port), "EV3LINK_FB": str(tmp / "fb"), "EV3_HOME": str(tmp / "home"),
       "EV3_ADDRESS": f"usb=127.0.0.1:{port + 1}"}
(tmp / "fb").write_bytes(b"\xff\xff\xff\xff" * (178 * 127) + b"\0\0\0\0" * 178)
fails = 0


def check(ok, text, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + text + ("" if ok else f": {detail}"), flush=True)
    fails += not ok


def ev3(*args, stdin=None, e=None, timeout=40):
    return subprocess.run([sys.executable, tool, *map(str, args)], capture_output=True, input=stdin, env=e or env, timeout=timeout,
                          stdin=None if stdin is not None else subprocess.DEVNULL, cwd=tmp / "src")


def start_link():
    return subprocess.Popen([link], env=env, stderr=open(tmp / "link.log", "a"))


@atexit.register
def clean():
    ev3("quit")
    server.kill()


server = start_link()
time.sleep(0.5)
r = ev3("status")
check(r.returncode == 0 and b"USB" in r.stdout, "finds the brick by itself", r)
started = time.monotonic()
r = ev3("ls")
check(r.returncode == 0 and time.monotonic() - started < 2, f"the second command is quick ({time.monotonic() - started:.2f} s)", r)
check((tmp / "keys").stat().st_mode & 0o77 == 0 and (tmp / "home" / "bricks.json").stat().st_mode & 0o77 == 0, "others cannot read the keys")

# every editor has its own copy, they must not end the shared process for each other
copy = tmp / "copy.pyz"
copy.write_bytes(pathlib.Path(tool).read_bytes())
os.utime(copy, (time.time() + 5000,) * 2)
running = lambda: json.loads((tmp / "home" / "daemon.json").read_text())["pid"]  # noqa: E731
before = running()
r = subprocess.run([sys.executable, copy, "ls"], capture_output=True, env=env, timeout=60)
check(r.returncode == 0 and running() == before, "a copy of the tool uses the same process", r)

(tmp / "src" / "a.py").write_text("import sys\nprint('ahoj', sys.argv[1:], flush=True)\nprint('x' * 50000)\nprint(input(), file=sys.stderr)\nsys.exit(3)\n")
r = ev3("run", "a.py", "--", "p\tq", "ž %41", stdin="žluťoučký\n".encode())
check(r.returncode == 3 and "['p\\tq', 'ž %41']" in r.stdout.decode() and "x" * 50000 in r.stdout.decode() and "žluťoučký" in r.stdout.decode(),
      "runs a program with arguments, input, output and the exit code", (r.returncode, r.stdout[-200:], r.stderr))
r = ev3("run", "a.py", stdin=b"\n")
check(b"uploaded" not in r.stderr, "an unchanged file is not sent again", r.stderr)
r = ev3("run", "none.py")
check(r.returncode == 125, "a missing file", r)

# a project
p = tmp / "src" / "robot"
r = ev3("new", "python", "robot")
check(r.returncode == 0 and (p / "ev3.json").exists() and (p / "typings" / "ev3core.py").exists(), "new project", r)
(p / "lib").mkdir()
(p / "lib" / "part.py").write_text("value = 7\n")
(p / "main.py").write_text("from lib.part import value\nprint(value, open('data.txt').read())\n")
(p / "data.txt").write_text("data")
r = ev3("run", "robot")
check(r.stdout == b"7 data\n" and (tmp / "programs" / "robot" / "lib" / "part.py").exists() and not (tmp / "programs" / "robot" / "typings").exists(),
      "runs a project with modules and data", r)

# files
blob = os.urandom(3_000_000)
(tmp / "src" / "blob").write_bytes(blob)
r = ev3("push", "blob", "folder x/ž blob")
r2 = ev3("get", "folder x/ž blob", "back")
check((tmp / "src" / "back").read_bytes() == blob, "3 MB there and back", (r, r2))
r = json.loads(ev3("ls", "folder x", "--json").stdout)
check(r[0]["name"] == "ž blob" and r[0]["size"] == len(blob), "list of files", r)
ev3("mv", "folder x/ž blob", "moved")
ev3("rm", "folder x")
check((tmp / "programs" / "moved").exists() and not (tmp / "programs" / "folder x").exists(), "moves and deletes")
r = ev3("rm", "/")
check(r.returncode == 125, "/ is not deleted", r)
check(not list((tmp / "programs").rglob("*.part*")), "no parts of files are left")

# control
(tmp / "src" / "loop.py").write_text("import time, subprocess\nsubprocess.Popen(['sleep', '77.5'])\nprint('go', flush=True)\nwhile True: time.sleep(1)\n")
box = []
t = threading.Thread(target=lambda: box.append(ev3("run", "loop.py")))
t.start()
for _ in range(100):
    if (tmp / "run" / "program").exists():
        break
    time.sleep(0.1)
time.sleep(0.5)
menu = socket.socket(socket.AF_UNIX)
menu.connect(str(tmp / "run" / "program.sock"))
check(menu.recv(100) == b"go\n", "the menu gets the output that was before it")
r = json.loads(ev3("info", "--json").stdout)
check(r["program"] == "loop.py" and r["state"]["program"] == "loop.py" and len(r["state"]["motors"]) == 4, "state", r)
ev3("stop")
t.join(10)
check(box and box[0].returncode == 143, "stop", box)
check(menu.recv(100) == b"\x00143", "the menu gets the exit code")
time.sleep(0.2)
check(subprocess.run(["pgrep", "-f", "sleep 77.5"], capture_output=True).returncode == 1, "no process of the program is left")

box.clear()
t = threading.Thread(target=lambda: box.append(ev3("run", "loop.py")))
t.start()
time.sleep(1.5)
r = ev3("run", "a.py", stdin=b"\n")
t.join(10)
check(r.returncode == 3 and box and box[0].returncode == 143, "a new program replaces the running one", (r, box))

# a shell starts its background jobs with Ctrl+C switched off, that must not reach this one
signal.signal(signal.SIGINT, signal.default_int_handler)
q = subprocess.Popen([sys.executable, tool, "run", "loop.py"], env=env, cwd=tmp / "src", stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
q.stdout.readline()
q.send_signal(signal.SIGINT)
check(q.wait(10) == 143, "Ctrl+C stops the program", q.returncode)
q = subprocess.Popen([sys.executable, tool, "run", "loop.py"], env=env, cwd=tmp / "src", stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
q.stdout.readline()
q.kill()
time.sleep(1.5)
check(not (tmp / "run" / "program").exists(), "a killed editor stops the program")
ev3("run", "-d", "loop.py")
time.sleep(1)
check((tmp / "run" / "program").exists(), "a detached program goes on")
ev3("stop")

r = ev3("exec", "echo out; echo err >&2; exit 5")
check(r.returncode == 5 and r.stdout == b"out\nerr\n", "command", r)
r = ev3("shell", stdin=b"echo $((6*7)); exit 4\n")
check(r.returncode == 4 and b"42" in r.stdout, "terminal", r)
r = ev3("screen", "s.png")
check((tmp / "src" / "s.png").read_bytes()[:4] == b"\x89PNG", "picture", r)
r = json.loads(ev3("screen", "--json").stdout)["data"]
check(r == "00" * 23 * 127 + "ff" * 22 + "c0", "pixels of the picture", r[-60:])

# the brick is restarted, the computer connects again by itself
server.terminate()
server.wait()
server = start_link()
r = ev3("ls")
check(r.returncode == 0, "connects again after a restart of the brick", r)

# Wi-Fi: only with a key
wifi = {**env, "EV3_ADDRESS": f"wifi=127.0.0.1:{port}"}
ev3("quit", e=wifi)
r = ev3("ls", e=wifi)
check(r.returncode == 0, "Wi-Fi with a key", r)
stranger = {**wifi, "EV3_HOME": str(tmp / "stranger")}
r = ev3("ls", "--wait", "3", e=stranger)
check(r.returncode == 125 and b"does not know this computer" in r.stderr, "Wi-Fi without a key is refused", r)
ev3("quit", e=stranger)
ev3("quit", e=wifi)


def raw(p, data):
    with socket.create_connection(("127.0.0.1", p), 3) as s:
        s.settimeout(3)
        s.recv(1000)
        s.sendall(data)
        try:
            return s.recv(1000)
        except (TimeoutError, ConnectionError):
            return b"?"


check(raw(port + 1, b"POST / HTTP/1.1\r\nHost: x\r\n\r\n") in (b"", b"?"), "a web page cannot connect")
check(raw(port + 1, b"A" * 5000) in (b"", b"?"), "a long line")
with socket.create_connection(("127.0.0.1", port + 1), 3) as s:
    s.recv(1000)
    s.sendall(b"HELLO " + b"1" * 32 + b" x " + b"2" * 32 + b" -\n")
    s.recv(1000)
    s.sendall(b"O\0\1\0\4info" + b"\0" * 8)
    s.settimeout(3)
    try:
        answer = s.recv(1000)
    except ConnectionError:
        answer = b""
check(answer == b"", "a wrong signature ends the connection", answer)
socks = [socket.create_connection(("127.0.0.1", port), 3) for _ in range(10)]
r = ev3("ls")
check(r.returncode == 0, "strangers in Wi-Fi do not take the place of the cable", r)
for s in socks:
    s.close()
check(server.poll() is None, "ev3link still runs")
fds = len(os.listdir(f"/proc/{server.pid}/fd"))
check(fds < 20, "no descriptors are lost", fds)

ev3("quit")

# two bricks at once, the chosen one is never replaced by the other
(tmp / "programs2").mkdir()
(tmp / "run2").mkdir()
second = subprocess.Popen([link], stderr=open(tmp / "link.log", "a"), env={
    **env, "EV3LINK_SERIAL": "00165300beef", "EV3LINK_PORT": str(port + 10), "EV3LINK_RUN": str(tmp / "run2"), "EV3LINK_KEYS": str(tmp / "keys2"), "EV3LINK_HOME": str(tmp / "programs2")})
atexit.register(second.kill)
both = {**env, "EV3_ADDRESS": f"usb=127.0.0.1:{port + 1} usb=127.0.0.1:{port + 11}"}
time.sleep(0.5)
ev3("status", e=both)
end = time.monotonic() + 25
bricks = []
while len([b for b in bricks if b["connected"]]) < 2 and time.monotonic() < end:
    time.sleep(0.3)
    bricks = json.loads(ev3("status", "--json", e=both).stdout or "{}").get("bricks", [])
check(len([b for b in bricks if b["connected"]]) == 2, "two bricks are connected", bricks)
other = next(b["serial"] for b in bricks if b["serial"] != "00165300beef")
ev3("push", "a.py", "--brick", "00165300beef", e=both)
check((tmp / "programs2" / "a.py").exists(), "--brick")
ev3("use", "00165300beef", e=both)
check(json.loads(ev3("info", "--json", e=both).stdout)["serial"] == "00165300beef", "ev3 use")
second.terminate()
second.wait(5)
time.sleep(0.5)
r = ev3("ls", "--wait", "3", e=both)
check(r.returncode == 125 and b"chosen but not connected" in r.stderr, "another brick is not used in place of the chosen one", r)
ev3("use", "auto", e=both)
check(json.loads(ev3("info", "--json", e=both).stdout)["serial"] == other, "ev3 use auto")

(tmp / "programs" / "same.py").mkdir()
(tmp / "src" / "same.py").write_text("")
r = ev3("push", "same.py", e=both)
check(r.returncode == 125 and b"ev3 rm same.py" in r.stderr, "a folder with the name of the program", r)

# a connection to a port of the brick, more data than fit into a slow connection
echo = socket.create_server(("127.0.0.1", 0))
threading.Thread(target=lambda: [s.sendall(s.recv(100)[::-1]) or s.close() for s in [echo.accept()[0]]], daemon=True).start()
r = ev3("connect", echo.getsockname()[1], stdin=b"abc", e=both)
check(r.stdout == b"cba", "connect", r)
r = ev3("connect", 1, e=both)
check(r.returncode == 125 and b"refused" in r.stderr, "connect to a closed port", r)
(tmp / "src" / "big").write_bytes(os.urandom(5_000_000))
r = ev3("push", "big", e=both)
check((tmp / "programs" / "big").read_bytes() == (tmp / "src" / "big").read_bytes(), "a big file", r)
ev3("quit", e=both)
server.terminate()
server.wait(5)
log = (tmp / "link.log").read_text()
check("runtime error" not in log and "Sanitizer" not in log, "sanitizers", log)
if fails:
    print(log, (tmp / "home" / "daemon.log").read_text())
print(f"RESULT {fails} failures")
sys.exit(bool(fails))
