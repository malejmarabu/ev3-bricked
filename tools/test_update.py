"""Tests an update of the whole system in an emulator: SD card, start, ev3 update, a power cut, a bad version.

usage: test_update.py <zImage> <dtb> <rootfs> <ev3.pyz> [update] [cut] [bad] [python] [java] [cpp] [nojava]

The kernel needs a driver of the network card of versatilepb (SMC91X). Run it as: unshare -r python3 test_update.py ...
Every test has its own emulator, so more of them can run at once.
"""
import json
import os
import pathlib
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

kernel, dtb, rootfs, tool = (pathlib.Path(p).resolve() for p in sys.argv[1:5])
here = pathlib.Path(__file__).resolve().parent
scripts = here.parent / "scripts"
tmp = pathlib.Path(tempfile.mkdtemp(prefix="ev3-update-", dir=os.environ.get("TMPDIR", "/var/tmp")))
fails = 0


def check(ok, text, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + text + ("" if ok else f": {detail}"), flush=True)
    fails += not ok


def sh(*words, **more):
    return subprocess.run([str(w) for w in words], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **more)


def version(number, change):
    """A copy of the system as another version and its update file"""
    root = tmp / number
    sh("cp", "-a", rootfs, root)
    boot = tmp / f"boot-{number}"
    boot.mkdir()
    (boot / "uImage").write_bytes(b"kernel " + number.encode() * 100000)
    (boot / "boot.scr").write_bytes(b"script")
    change(root)
    sh(scripts / "build_update.py", "manifest", root, number)
    out = tmp / f"{number}.ev3update"
    sh(scripts / "build_update.py", "pack", root, boot / "uImage", boot / "boot.scr", out)
    return root, boot, out


def board():
    """The SD card of QEMU has another interrupt than the one in the description of the board, and it is always inserted."""
    out = tmp / "board.dtb"
    shutil.copy(dtb, out)
    sh("fdtput", out, "/amba/fpga/mmc@5000", "non-removable")
    sh("fdtput", "-t", "x", out, "/amba/fpga/mmc@5000", "interrupts-extended", "c", "16", "c", "1")
    sh("fdtput", "-t", "s", out, "/amba/fpga/mmc@b000", "status", "disabled")
    return out


def grow(path):  # a program works also with something at its end
    with open(path, "ab") as f:
        f.write(b"\0" * 16)


def card(root, boot):
    """Image of the SD card like the one of build.sh. The card of the emulator is very slow, so the
    tests that do not need it have the system in the memory."""
    out, fat, ext = tmp / "card.img", tmp / "p1", tmp / "p2"
    test = root / "etc/init.d/S29test.bg"  # the network card of the emulator goes to the network of the cable
    test.write_text("#!/bin/sh\nwhile ! ip link show br0 >/dev/null 2>&1; do sleep 0.2; done\nip link set eth0 up\nip link set eth0 master br0\nip addr add 10.0.2.15/24 dev br0\n")
    test.chmod(0o755)
    (root / "init").symlink_to("sbin/init")
    with open(tmp / "ram", "wb") as f:
        subprocess.run("find . | cpio --quiet -o -H newc", shell=True, cwd=root, stdout=f, check=True)
    (root / "init").unlink()
    with open(fat, "wb") as f:
        f.truncate(32 << 20)
    sh("mkfs.vfat", "-F", "32", fat)
    sh("mcopy", "-i", fat, boot / "uImage", boot / "boot.scr", "::")
    sh("mke2fs", "-t", "ext4", "-d", root, "-E", "lazy_itable_init=0", ext, "400M")
    with open(out, "wb") as f:
        f.truncate(512 << 20)
    sh("sfdisk", out, input=b"2048,65536,c\n67584,819200,L\n")
    for part, at in ((fat, 1), (ext, 33)):
        sh("dd", f"if={part}", f"of={out}", "bs=1M", f"seek={at}", "conv=notrunc,sparse")
    test.unlink()


class Brick:
    def __init__(self, name, ram):
        with socket.create_server(("127.0.0.1", 0)) as s:
            self.port = s.getsockname()[1]
        self.log, self.image = tmp / f"{name}.log", tmp / f"{name}.qcow2"
        sh("qemu-img", "create", "-f", "qcow2", "-b", tmp / "card.img", "-F", "raw", self.image)
        self.env = {**os.environ, "EV3_HOME": str(tmp / f"home-{name}"), "EV3_ADDRESS": f"usb=127.0.0.1:{self.port}"}
        self.process = None
        self.disk = (["-m", "256", "-initrd", str(tmp / "ram")] if ram else ["-m", "64" if name == "nojava" else "128", "-drive", f"file={self.image},if=sd,format=qcow2"])

    def on(self):
        self.process = subprocess.Popen(
            ["qemu-system-arm", "-M", "versatilepb", "-nographic", "-monitor", "none", "-audio", "none", "-kernel", str(kernel), "-dtb", str(dtb),
             *self.disk, "-nic", f"user,hostfwd=tcp:127.0.0.1:{self.port}-10.0.2.15:3018",
             "-append", "console=ttyAMA0 root=/dev/mmcblk0p2 rootfstype=ext4 rw rootwait panic=5 fw_devlink=off loglevel=7"],
            stdin=subprocess.DEVNULL, stdout=open(self.log, "ab"), stderr=subprocess.STDOUT)

    def cut(self):
        self.process.send_signal(signal.SIGKILL)
        self.process.wait()

    def ev3(self, *words, wait=90):
        r = subprocess.run([sys.executable, str(tool), str(words[0]), "--wait", str(wait), *map(str, words[1:])], env=self.env, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=900)
        return r.returncode, r.stdout, r.stderr

    def shell(self, command, wait=90):
        return self.ev3("exec", command, wait=wait)[1].strip()

    def until(self, version, limit=400):
        end = time.monotonic() + limit
        while time.monotonic() < end:
            now = self.shell("[ -e /.update/state ] || head -1 /etc/bricked-release", 20)
            if now == version:
                return True
            time.sleep(2)
        return False

    def close(self):
        subprocess.run([sys.executable, str(tool), "quit"], env=self.env, capture_output=True)
        if self.process:
            self.cut()


KERNEL = "sha256sum /media/bootfs/uImage /media/bootfs/uImage.old 2>/dev/null | cut -c1-12 | tr '\\n' ' '"


def update(b):
    b.on()
    check(b.shell("head -1 /etc/bricked-release", 240) == "1.0.0", "the brick starts", b.log.read_text(errors="replace")[-1500:])
    b.shell("echo mine >> /etc/passwd; echo 'print(5)' > /home/root/bricked/programs/my.py; mkdir -p /etc/test; echo 1 > /etc/test/mine")
    before = b.shell(KERNEL)
    start = time.monotonic()
    code, out, err = b.ev3("update", tmp / "1.0.1.ev3update", "--yes")
    check(code == 0 and "version 1.0.1" in out, f"ev3 update ({time.monotonic() - start:.0f} s)", (code, out, err[-600:], b.log.read_text(errors="replace")[-1500:]))
    check(b.until("1.0.1"), "the new version is confirmed", b.shell("cat /.update/state; ls /.update; cat /tmp/logfile"))
    for text, command, wanted in (("a new file", "cat /usr/lib/ev3/new", "new"), ("a deleted file", "[ -e /etc/old ] || echo gone", "gone"),
                                  ("settings of the user stay", "tail -1 /etc/passwd; cat /etc/test/mine", "mine\n1"),
                                  ("programs of the user stay", "cat /home/root/bricked/programs/my.py", "print(5)"),
                                  ("the backup is deleted", "sleep 3; [ -e /.update ] || echo gone", "gone"),
                                  ("the old kernel is kept", KERNEL, None)):
        got = b.shell(command)
        check(got == wanted if wanted else len(got.split()) == 2 and got.split()[1] == before.split()[0] != got.split()[0], text, got)
    code, out, err = b.ev3("update", tmp / "1.0.1.ev3update", "--yes")
    check(code and "already installed" in err, "it is not installed twice", err)
    code, out, err = b.ev3("update", tmp / "1.0.0.ev3update", "--yes")
    check(code and "newer version" in err, "an older version needs --force", err)
    code, out, err = b.ev3("rename", "robot")
    check(code == 0 and b.shell("hostname") == "robot" and json.loads(b.ev3("status", "--json")[1])["bricks"][0]["name"] == "robot", "rename", err)
    code, out, err = b.ev3("ssh", "true")
    check("password" in err, "ssh explains that there is no password", err)
    boots = b.log.read_text(errors="replace").count("Booting Linux")
    b.ev3("reboot")
    end = time.monotonic() + 120
    while b.log.read_text(errors="replace").count("Booting Linux") == boots and time.monotonic() < end:
        time.sleep(1)
    check(b.shell("cut -d. -f1 /proc/uptime", 240).isdigit() and time.monotonic() < end, "reboot")
    code, out, err = b.ev3("off")
    check(code == 0 and "lost" not in err, "off without an error", err)
    end = time.monotonic() + 60
    while time.monotonic() < end and "Power down" not in b.log.read_text(errors="replace")[-600:] and "halted" not in b.log.read_text(errors="replace")[-600:]:
        time.sleep(1)
    check(time.monotonic() < end, "off", b.log.read_text(errors="replace")[-300:])


def cut(b):
    """The power goes away while PID 1 installs the files."""
    b.on()
    b.shell("true", 240)
    code, out, err = b.ev3("update", tmp / "1.0.1.ev3update", "--yes", "--no-restart")
    check(code == 0, "the update is prepared", err)
    seen = b.log.read_text(errors="replace").count("Booting Linux")
    b.ev3("reboot")
    for delay in (0.6, 0.9, 1.3):
        end = time.monotonic() + 60
        while b.log.read_text(errors="replace").count("Booting Linux") == seen and time.monotonic() < end:
            time.sleep(0.05)
        time.sleep(delay + 1.5)
        b.cut()
        seen = b.log.read_text(errors="replace").count("Booting Linux")
        b.on()
    # When every one of these starts was cut, the new version counts as one that does not start.
    end = time.monotonic() + 500
    now = ""
    while now not in ("1.0.0", "1.0.1") and time.monotonic() < end:
        now = b.shell("[ -e /.update/state ] || head -1 /etc/bricked-release", 20)
        time.sleep(1)
    check(now, f"the brick works after three power cuts with version {now}", b.log.read_text(errors="replace")[-2000:])
    wrong = b.shell("cd /; grep '^F' /usr/lib/ev3/manifest | grep -v ' etc/' | cut -d' ' -f3,5- | sed 's/ /  /' | sha256sum -c 2>&1 | grep -v ': OK'")
    check(wrong == "", "all files are right", wrong[:500])


def bad(b):
    b.on()
    b.shell("true", 240)
    before = b.shell(KERNEL)
    code, out, err = b.ev3("update", tmp / "1.0.2.ev3update", "--yes", "--no-restart")
    check(code == 0, "a bad version is prepared", err)
    b.ev3("reboot")
    time.sleep(10)
    check(b.until("1.0.0", 700), "a version without a menu is taken back", b.log.read_text(errors="replace")[-2000:])
    check("did not start" in b.shell("cat /.update/failed") and b.shell("sha256sum /media/bootfs/uImage | cut -c1-12") == before.split()[0], "its kernel as well")
    check(b.shell("pidof ev3menu") != "", "the menu works again")
    code, out, err = b.ev3("update", tmp / "1.0.3.ev3update", "--yes")
    check(code and "cannot run" in err, "a system that cannot run at all is refused", err)


def debug(what):
    def run(b):
        b.on()
        b.shell("true", 240)
        r = subprocess.run([sys.executable, str(here / "test_debug.py"), "-", str(tool), what], env={**b.env, "EV3_TEST_WAIT": "120"}, text=True, stdin=subprocess.DEVNULL)
        check(r.returncode == 0, f"debugger on the brick: {what}")
    return run


def nojava(b):
    """A release has no Java, ev3 java installs it. With the memory of a real brick, it takes 9 minutes."""
    b.on()
    home = "/home/root/bricked"
    b.shell(f"rm -rf {home}/jre {home}/ejre*", 240)
    hello = tmp / "Hello.java"
    hello.write_text('public class Hello { public static void main(String[] a) { System.out.println("java " + System.getProperty("java.version")); } }')
    code, out, err = b.ev3("run", hello)
    check(code == 127 and "ev3 java" in err + out, "a program without Java explains what to do", (code, out, err))
    file = os.environ.get("EV3_TEST_JAVA")  # the package that was already downloaded
    code, out, err = b.ev3("java", *([file] if file else []))
    check(code == 0 and "version" in out and "slower" not in out, "ev3 java", (code, out, err[-800:], b.shell("tail -20 /tmp/java-cache.log")))
    check("classes.jsa" in b.shell(f"ls {home}/jre/lib/*/client; ls {home}/*.gz"), "the archive of classes")
    code, out, err = b.ev3("java", "--json")
    check(code == 0 and json.loads(out)["already"], "a brick with Java does not get it again", (code, out, err))
    code, out, err = b.ev3("run", hello)
    check(code == 0 and out.startswith("java 1.8"), "Java works", (code, out, err))
    start = time.monotonic()
    code, out, err = b.ev3("run", here / "TestJava.java")
    check(code == 0 and "everything works" in out, f"the parts of Java that programs use ({time.monotonic() - start:.0f} s)", (code, out, err[-1500:]))
    check("MemTotal" in out, "memory: " + " ".join(out.partition("MemTotal")[2].split()[1:2]) + " kB")
    r = subprocess.run([sys.executable, str(here / "test_debug.py"), "-", str(tool), "java"], env={**b.env, "EV3_TEST_WAIT": "120"}, text=True, stdin=subprocess.DEVNULL)
    check(r.returncode == 0, "the debugger works with it")


tests = {"nojava": nojava, "update": update, "cut": cut, "bad": bad, "python": debug("python"), "java": debug("java"), "cpp": debug("cpp")}
wanted = sys.argv[5:] or ["update", "cut", "bad", "python", "java"]


def change(root):
    for f in ("lib/libc.so.6", "sbin/init", "usr/bin/ev3menu", "usr/bin/ev3link"):
        grow((root / f).resolve())
    (root / "usr/lib/ev3/new").write_text("new")
    (root / "etc/old").unlink()
    (root / "etc/passwd").write_text((root / "etc/passwd").read_text() + "other\n")


def broken(root):
    (root / "usr/bin/ev3menu").write_text("#!/bin/sh\nexit 1\n")


def dead(root):
    (root / "sbin/init").write_bytes(b"\x7fELF nothing")


try:
    dtb = board()
    first, boot, _ = version("1.0.0", lambda root: (root / "etc/old").write_text("old"))
    if {"update", "cut"} & set(wanted):
        original = rootfs
        rootfs = first
        version("1.0.1", change)
        rootfs = original
    if "bad" in wanted:
        rootfs = first
        version("1.0.2", broken)
        version("1.0.3", dead)
    card(first, boot)
    print("the images are ready", flush=True)
    children = []
    for name in wanted:
        pid = os.fork()
        if pid == 0:
            fails = 0
            b = Brick(name, name in ("python", "java", "cpp"))
            out = open(tmp / f"{name}.txt", "w", buffering=1)
            os.dup2(out.fileno(), 1)
            os.dup2(out.fileno(), 2)
            try:
                tests[name](b)
            except Exception as e:  # noqa: BLE001
                check(False, name, f"{type(e).__name__}: {e}")
            b.close()
            os._exit(min(fails, 100))
        children.append((name, pid))
    for name, pid in children:
        fails += os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
        print(f"--- {name}\n" + (tmp / f"{name}.txt").read_text(), end="", flush=True)
finally:
    if not os.environ.get("KEEP"):
        shutil.rmtree(tmp, ignore_errors=True)
print(f"RESULT {fails} failures")
sys.exit(bool(fails))
