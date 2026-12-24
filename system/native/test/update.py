"""Tests update.c on this computer: installs, goes on after a power cut at any moment and takes back a bad version.

usage: update.py
"""
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

here = pathlib.Path(__file__).resolve().parent
tmp = pathlib.Path(tempfile.mkdtemp())
(tmp / "main.c").write_text('''
#define _GNU_SOURCE
#include "update.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
/* the power goes away before the n-th change of the disk */
static int left = -1;
static void cut(void) { if (left > 0 && --left == 0) _exit(99); }
#define WRAP(ret, name, args, call) ret __real_##name args; ret __wrap_##name args { cut(); return __real_##name call; }
WRAP(int, rename, (const char *a, const char *b), (a, b))
WRAP(int, linkat, (int a, const char *b, int c, const char *d, int e), (a, b, c, d, e))
WRAP(int, unlink, (const char *a), (a))
WRAP(int, symlink, (const char *a, const char *b), (a, b))
WRAP(int, chmod, (const char *a, mode_t b), (a, b))
WRAP(int, mkdir, (const char *a, mode_t b), (a, b))
WRAP(ssize_t, write, (int a, const void *b, size_t c), (a, b, c))
int main(int c, char **v) {
    if (c > 4) left = atoi(v[4]);
    if (!strcmp(v[1], "boot")) return update_at_boot(v[2], v[3], NULL);
    return update_confirm(v[2]);
}
''')
names = "rename linkat unlink symlink chmod mkdir write".split()
subprocess.run(["gcc", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", f"-I{here.parent / 'src'}", tmp / "main.c", here.parent / "src" / "update.c",
                "-o", tmp / "t", *(f"-Wl,--wrap={n}" for n in names)], check=True)
fails = 0


def check(ok, text, detail=""):
    global fails
    if not ok or detail is not None:
        print(("ok    " if ok else "FAIL  ") + text + ("" if ok else f": {detail}"))
    fails += not ok


root, boot = tmp / "root", tmp / "boot"
OLD = {"lib/libc.so": "old libc", "usr/bin/a": "old a", "usr/bin/gone": "gone", "usr/bin/b": "old a", "etc/same": "same"}
NEW = {"lib/libc.so": "new libc", "usr/bin/a": "new a", "usr/bin/b": "new a", "etc/same": "same", "usr/lib/new dir/file": "fresh", "opt/x": "x"}
sha = lambda t: hashlib.sha256(t.encode()).hexdigest()  # noqa: E731


def prepare(broken=False):
    for d in (root, boot):
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir()
    for n, t in OLD.items():
        (root / n).parent.mkdir(parents=True, exist_ok=True)
        (root / n).write_text(t)
    (root / "lib/libc.so.6").symlink_to("libc.so")
    (boot / "uImage").write_text("old kernel")
    u = root / ".update" / "files"
    u.mkdir(parents=True)
    for t in ["new libc", "new a", "fresh", "x", "new kernel"]:
        (u / sha(t)).write_text(t)
    plan = [f"F 755 {sha('new libc')} 1000 lib/libc.so", "L libnew.so\tlib/libc.so.6", f"C 755 {sha('new a')} 1000 usr/bin/a", f"F 644 {sha('new a')} 2000 usr/bin/b",
            "D 750 usr/lib/new dir", f"F 644 {sha('fresh')} 1000 usr/lib/new dir/file", f"F 600 {sha('x')} 1000 opt/x", "X usr/bin/gone", f"B {sha('new kernel')} uImage"]
    if broken:
        plan.append(f"F 644 {sha('missing')} 1000 usr/bin/missing")
    (root / ".update/plan").write_text("\n".join(plan) + "\n")
    (root / ".update/state").write_text("ready\n")


def run(what, *more):
    return subprocess.run([tmp / "t", what, root, boot, *map(str, more)], capture_output=True, text=True)


def state(old):
    files = OLD if old else NEW
    have = {str(p.relative_to(root)): p.read_text() for p in root.rglob("*") if p.is_file() and not p.is_symlink() and ".update" not in p.parts}
    link = os.readlink(root / "lib/libc.so.6") == ("libc.so" if old else "libnew.so")
    return have == files and link and (boot / "uImage").read_text() == ("old kernel" if old else "new kernel"), have


prepare()
r = run("boot")
check(r.returncode == 2, "asks for a restart after a new kernel", r)
check(*[state(False)[0], "all files are new", state(False)[1]])
check((root / "usr/bin/a").stat().st_mode & 0o777 == 0o755 and (root / "usr/bin/b").stat().st_mtime == 2000 and (root / "usr/lib/new dir").stat().st_mode & 0o777 == 0o750,
      "modes and times")
check((boot / "uImage.old").read_text() == "old kernel", "the old kernel is kept")
check(run("boot").returncode == 0 and run("confirm").returncode == 1 and run("boot").returncode == 0 and state(False)[0], "a menu that works confirms it")

prepare()
run("boot")
check([run("boot").returncode for _ in range(4)] == [0, 0, 0, 2] and state(True)[0], "a version that does not start is taken back", state(True)[1])
check((root / ".update/failed").exists() and run("boot").returncode == 0, "and it stays so")

prepare(broken=True)
r = run("boot")
check(r.returncode == 2 and state(True)[0], "an update that is not complete is taken back", (r, state(True)[1]))

# the power goes away at every possible moment
cuts = 0
for n in range(1, 500):
    prepare()
    r = run("boot", n)
    if r.returncode != 99:
        break
    cuts += 1
    for _ in range(3):
        if run("boot").returncode == 0:
            break
    good, have = state(False)
    if not good:
        check(False, f"a power cut before change {n}", have)
check(cuts > 40, f"goes on after a power cut at {cuts} different moments", cuts)
for n in range(1, 500):  # and while the old version comes back
    prepare()
    run("boot")
    for _ in range(3):
        run("boot")
    r = run("boot", n)
    if r.returncode != 99:
        break
    for _ in range(3):
        if run("boot").returncode == 0:
            break
    good, have = state(True)
    if not good:
        check(False, f"a power cut at change {n} of the way back", have)
check(n > 8, f"the way back survives a power cut at {n - 1} moments")

prepare()
(root / ".update/plan").write_text(f"F 644 {sha('x')} 1 ../../evil\n")
r = run("boot")
check(not (tmp / "evil").exists() and state(True)[0], "a path outside of the system is refused", r)
shutil.rmtree(tmp)
print(f"RESULT {fails} failures")
sys.exit(bool(fails))
