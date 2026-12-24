"""The command line"""

import argparse
import hashlib
import json
import os
import pathlib
import queue
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
import zlib

from . import __version__, build, client, daemon, store, templates
from .link import LinkError

WIDTH, HEIGHT = 178, 128


def note(text):
    print(text, file=sys.stderr, flush=True)


class patient:
    """Goes through data of the network so that Ctrl+C works in Windows too. Can go on after it."""

    def __init__(self, iterable):
        self.items = queue.Queue()
        threading.Thread(target=self.read, args=(iterable,), daemon=True).start()

    def read(self, iterable):
        try:
            for item in iterable:
                self.items.put((item, None))
            self.items.put((None, StopIteration()))
        except Exception as e:  # noqa: BLE001 - it is raised again in the other thread
            self.items.put((None, e))

    def __iter__(self):
        return self

    def __next__(self):
        while True:
            try:
                item, error = self.items.get(timeout=0.2)
            except queue.Empty:
                continue
            if error:
                raise error
            return item


def request(args, *words, **options):
    return client.Request(*words, brick=args.brick, wait=args.wait, **options)


def fetch(args, *words):
    return b"".join(patient(request(args, *words)))


def show(args, value, text):
    print(json.dumps(value) if args.json else text, flush=True)


# ---------------------------------------------------------------- commands


def cmd_status(args):
    """show bricks and how they are connected"""

    def text(s):
        lines = []
        for b in s["bricks"]:
            how = {"usb": "USB cable", "wifi": "Wi-Fi", "bluetooth": "Bluetooth"}.get(b["transport"], "not connected")
            power = f"  {b['battery']} %" if b.get("battery") is not None else ""
            lines.append(f"{'*' if b['current'] else ' '} {b['name']:<20} {b['serial']}  {how}{power}")
        return "\n".join(lines) + (f"\n{s['problem']}" if s["problem"] else "") if lines or s["problem"] else "no brick is connected"

    if args.follow:
        for s in patient(client.follow()):
            show(args, s, text(s))
        return 0
    s = client.status(args.wait if args.wait < 20 else 6, args.brick, args.all)
    show(args, s, text(s))
    return 0 if any(b["connected"] for b in s["bricks"]) else 1


def cmd_info(args):
    """details about the brick"""
    info = json.loads(fetch(args, "info"))
    info["state"] = json.loads(fetch_first(args, "watch", 1000))
    show(args, info, "\n".join([
        f"name        {info['name']}", f"serial      {info['serial']}", f"model       {info['model']}", f"system      {info.get('os') or '-'} (Linux {info['kernel']})",
        f"addresses   {info['addresses']}", f"free space  {info['free'] >> 20} MB",
        f"battery     {info['state']['battery']['percent']} % ({info['state']['battery']['mv'] / 1000:.2f} V)",
        f"program     {info['program'] or '-'}"]))
    return 0


def fetch_first(args, *words):
    r = request(args, *words)
    data = b""
    for part in patient(r):
        data += part
        try:
            json.loads(data)
        except ValueError:
            continue
        r.cancel()
        return data
    raise LinkError("no answer")


def upload(args, plan):
    """Sends what has changed, returns the full path of the main file."""
    there = {}
    try:
        for line in fetch(args, "sums", plan.folder or plan.main).decode().splitlines():
            digest, _, name = line.partition("\t")
            there[(plan.folder + "/" if plan.folder else "") + urllib.parse.unquote(name)] = digest
    except LinkError:
        pass
    changed = [f for f in plan.files if there.get(f[1]) != hashlib.sha256(f[0].read_bytes()).hexdigest()]
    total, done, start = sum(f[0].stat().st_size for f in changed), 0, time.monotonic()
    for local, remote, program in changed:
        r = request(args, "put", remote, "x" if program else "-")
        data = local.read_bytes()
        for i in range(0, len(data), 16384):
            r.send(data[i : i + 16384])
            done += len(data[i : i + 16384])
            if sys.stderr.isatty() and total > 100000:
                print(f"\ruploading {done * 100 // total} %", end="", file=sys.stderr, flush=True)
        r.end()
        try:
            for _ in patient(r):
                pass
        except LinkError as e:
            if "Is a directory" not in str(e):
                raise
            raise LinkError(f"a folder {remote} is already on the brick. Rename the program, or delete the folder: ev3 rm {remote}") from e
    if changed:
        if sys.stderr.isatty() and total > 100000:
            print("\r", end="", file=sys.stderr)
        many = f"{len(changed)} files" if len(changed) != 1 else changed[0][1]
        note(f"uploaded {many} ({total / 1024:.1f} kB) in {time.monotonic() - start:.1f} s")
    return plan.main


def forward_input(r):
    def read():
        try:
            while True:
                data = os.read(0, 4096)
                if not data:
                    break
                r.send(data)
            r.end()
        except OSError:
            pass

    threading.Thread(target=read, daemon=True).start()


def follow_program(r):
    out = sys.stdout.buffer
    stopped = False
    data = patient(r)
    while True:
        try:
            for part in data:
                out.write(part)
                out.flush()
            return int(r.result or 0)
        except KeyboardInterrupt:
            if stopped:
                raise
            stopped = True
            note("stopping the program")
            r.cancel()


def tunnel(sock, r):
    """Passes data between a socket and a port of the brick."""

    def up():
        try:
            while data := sock.recv(16384):
                r.send(data)
            r.end()
        except OSError:
            r.cancel()

    threading.Thread(target=up, daemon=True).start()
    try:
        for data in r:
            sock.sendall(data)
    except (OSError, LinkError):
        pass
    sock.close()


def forward(server, brick, port, limit=60):
    while True:
        sock, _ = server.accept()
        end = time.monotonic() + limit
        while True:  # the program on the brick needs a moment to start
            try:
                r = client.Connection(port, brick)
                break
            except LinkError:
                if time.monotonic() > end:
                    sock.close()
                    r = None
                    break
                time.sleep(0.2)
        if r:
            threading.Thread(target=tunnel, args=(sock, r), daemon=True).start()


def cmd_dap(_):
    """debug adapter for editors (Debug Adapter Protocol)"""
    from . import dap

    dap.main()
    return 0


def cmd_connect(args):
    """connect the input and output with a port of the brick itself"""
    r = client.Connection(args.port, args.brick, args.wait)
    forward_input(r)
    for part in patient(r):
        sys.stdout.buffer.write(part)
        sys.stdout.buffer.flush()
    return 0


def cmd_ssh(args):
    """open SSH, also over Bluetooth. Its password is set on the brick: Network > SSH"""
    if not shutil.which("ssh"):
        raise LinkError("the program ssh was not found")
    try:
        r = client.Connection(22, args.brick, args.wait)
        r.cancel()
    except LinkError as e:
        if "refused" not in str(e):
            raise
        raise LinkError("SSH is off. Set a password on the brick: Network > SSH. The command ev3 shell works without it.") from e
    base = client.archive()
    tool = [sys.executable, str(base if base.is_file() else base / "ev3tool" / "__main__.py"), "connect", "22", "--brick", r.brick]
    quoted = " ".join(f'"{w}"' for w in tool)
    return subprocess.call(["ssh", "-o", f"ProxyCommand={quoted}", "-o", f"HostKeyAlias=ev3-{r.brick}", f"root@{r.brick}", *args.command])


def power(args, what):
    r = request(args, "power", what)  # an error here means that there is no brick
    try:
        for _ in patient(r):
            pass
    except LinkError as e:
        if "lost" not in str(e):
            raise  # otherwise it was faster than its answer


def cmd_reboot(args):
    """restart the brick"""
    power(args, "reboot")
    note("the brick restarts")
    return 0


def cmd_off(args):
    """switch the brick off"""
    power(args, "off")
    note("the brick switches off")
    return 0


def cmd_rename(args):
    """change the name of the brick, also in Bluetooth"""
    name = "'" + args.name.replace("'", "'\\''") + "'"
    r = request(args, "exec", f"ev3net host name {name} && ev3net bt name {name}")
    text = b"".join(patient(r)).decode("utf-8", "replace").strip()
    if int(r.result or 0):
        raise LinkError(text or "the name was not changed")
    settings = store.read("settings.json", {})
    if settings.get("brick") == r.brick:
        settings["brick"] = args.name
        store.write("settings.json", settings)
    client.stop()  # the next connection gets the new name
    return 0


def steps(args):
    """progress(what, done, total) for the terminal, a file or an editor"""
    last = [None]

    def progress(what, done, total):
        now = (what, done * 100 // total)
        if now == last[0]:
            return
        last[0] = now
        if args.json:
            print(json.dumps({"step": what, "percent": now[1]}), flush=True)
        elif sys.stderr.isatty() or now[1] % 10 == 0:
            print(f"\r{what} {now[1]} % ", end="" if sys.stderr.isatty() else "\n", file=sys.stderr, flush=True)

    return progress


def cmd_update(args):
    """install a new version of the system, without a file from the chosen project on GitHub"""
    from . import update  # with HTTPS, which is slow to load

    if args.source is not None:
        update.set_source(args.source)
        return 0
    progress = steps(args)
    if args.check or not args.file:
        found = update.check(args.brick, args.wait)
        release = found["release"]
        text = (f"installed {found['installed'] or 'an old version'}, " + (
            f"{release['version']} is available" if found["available"] else "this is the newest one" if release
            else "no source of updates is set, see: ev3 update --source owner/name" if not found["source"] else f"{found['source']} has no release"))
        if args.check or not (release and (found["available"] or args.force)):
            show(args, found, text)
            return 0
        note(text + (f"\n\n{release['notes']}\n" if release["notes"] else ""))
    else:
        release = None
    if not args.yes:
        if not sys.stdin.isatty():
            raise LinkError("add --yes to install it without a question")
        if input("Install it and restart the brick? [y/N] ").strip().lower() not in ("y", "yes", "a", "ano"):
            return 1
    path = update.download(release, progress) if release else args.file
    version, brick, java = update.install(path, args.brick, args.wait, progress, args.force)
    if args.no_restart:
        note(f"\n{version} is ready, it will be installed when the brick starts next time")
        return 0
    if not update.restart(brick, version, progress):
        note(f"\n{version} is being installed, but the brick has not connected again yet. Look at its display.")
        return 1
    if java:
        progress("preparing Java", 1, 1)
        update.prepare_java(brick)
    show(args, {"step": "done", "percent": 100, "version": version}, f"\nthe brick has version {version}")
    return 0


def cmd_java(args):
    """install the Java runtime on the brick, releases of the system are without it"""
    from . import java

    if not args.path and not args.json:
        note(f"OpenJDK 8 from Azul, {java.SIZE // 1000000} MB (license GPL-2.0 with the Classpath exception)\nIt takes several minutes, do not turn the brick off.")
    text, already = java.install(args.path, args.brick, args.wait, steps(args), args.force)
    show(args, {"step": "done", "percent": 100, "version": text, "already": already},
         f"the brick has it already: {text}\nev3 java --force installs it again" if already else f"\n{text}")
    return 0


def console(args):
    """The kind of the terminal that the program on the brick gets"""
    if args.console:
        return args.console
    if not sys.stdin.isatty() or args.no_input:
        return ""
    return "xterm" if sys.stdout.isatty() and colors() else "dumb"


def colors():
    if sys.platform != "win32":
        return True
    import ctypes

    out, mode = ctypes.windll.kernel32.GetStdHandle(-11), ctypes.c_uint()
    return bool(ctypes.windll.kernel32.GetConsoleMode(out, ctypes.byref(mode)) and ctypes.windll.kernel32.SetConsoleMode(out, mode.value | 4))


def data_files(args, program):
    """Files where a program keeps its data: path -> size and time. Programs without a folder share the main one."""
    folder = program.rpartition("/")[0]
    found, todo = {}, [folder]
    while todo and len(found) < 1000:
        now = todo.pop()
        for line in fetch(args, "list", now).decode().splitlines():
            kind, size, changed, name = line.split("\t")
            name = urllib.parse.unquote(name)
            path = f"{now}/{name}" if now else name
            if kind != "d":
                found[path] = (size, changed)
            elif folder and name != "__pycache__" and not name.startswith(".") and path.count("/") < 5:
                todo.append(path)
    return found


def written(args, program, before):
    """What the program has created or changed"""
    if before is None:
        return []
    try:
        return sorted(p for p, v in data_files(args, program).items() if before.get(p) != v and not p.endswith((".pyc", ".part")))
    except LinkError:
        return []


def play(args, program, *arguments, token=None):
    """Starts a program or finds a running one, passes its input and output and returns its exit code"""
    before = None
    if program:
        try:
            before = data_files(args, program)
        except LinkError:
            pass
    r = client.Program(program, *arguments, brick=args.brick, wait=args.wait, terminal=console(args), token=token,
                       lost=lambda: note("\nthe connection is lost, the program goes on. Looking for the brick, Ctrl+C or Stop ends only the waiting."),
                       found=lambda: note("the brick is connected again"))
    args.brick = args.brick or r.brick
    if program:
        note(f"{program} runs on {r.brick} ({r.transport})")
    if not args.no_input:
        forward_input(r)
    code = follow_program(r)
    note(f"the program has ended ({code})")
    files = written(args, program, before) if program else []
    if files:
        shown = ", ".join(files[:5]) + (f" and {len(files) - 5} more" if len(files) > 5 else "")
        note(f"it has written {shown}. Download: ev3 get \"{files[0]}\"")
    if args.report:
        pathlib.Path(args.report).write_text(json.dumps({"code": code, "brick": r.brick, "program": program, "files": files}), encoding="utf-8")
    return code


def cmd_attach(args):
    """show the output of the running program and send it input"""
    return play(args, None, token="")


def cmd_run(args):
    """build, upload and start a program, a source file or a project"""
    plan = build.prepare(args.path, debug=bool(args.debug))
    if args.debug and plan.kind != "java":
        raise LinkError("--debug opens a port for a Java debugger, other languages are debugged from an editor or with: ev3 dap")
    main = upload(args, plan)
    if args.debug:
        from . import dap

        # a connection of the debugger from this computer goes to the JVM
        server = socket.create_server(("127.0.0.1", args.debug))
        r = request(args, "debug", dap.PORT, main, *args.arguments)
        threading.Thread(target=forward, args=(server, r.brick, dap.PORT), daemon=True).start()
    elif args.detach:
        r = request(args, "run", main, *args.arguments, detach=True)
    else:
        return play(args, main, *args.arguments)
    note(f"{main} runs on {r.brick} ({r.transport})")
    if args.detach:
        time.sleep(0.2)
        return 0
    if not args.no_input:
        forward_input(r)
    try:
        code = follow_program(r)
    except LinkError as e:
        if "lost" not in str(e):
            raise
        note("the brick is not connected any more, it was switched off or is too far")
        return 125
    note(f"the program has ended ({code})")
    return code


def cmd_push(args):
    """build and upload, do not start it"""
    if args.to:
        local = pathlib.Path(args.path)
        to = args.to + local.name if args.to.endswith("/") else args.to
        plan = build.Plan([(local, to, os.access(local, os.X_OK) and sys.platform != "win32")], to)
    else:
        plan = build.prepare(args.path)
    note(f"{upload(args, plan)} is on the brick")
    return 0


def cmd_build(args):
    """only build it on this computer"""
    plan = build.prepare(args.path)
    show(args, {"files": [str(f[0]) for f in plan.files], "main": plan.main}, "\n".join(str(f[0]) for f in plan.files))
    return 0


def cmd_stop(args):
    """stop the running program"""
    fetch(args, "stop")
    return 0


def cmd_start(args):
    """start a program that is already on the brick"""
    if not args.detach:
        return play(args, args.path, *args.arguments)
    request(args, "run", args.path, *args.arguments, detach=True)
    time.sleep(0.2)
    return 0


def cmd_ls(args):
    """list a folder, programs without a path"""
    out = []
    for line in fetch(args, "list", args.path).decode().splitlines():
        kind, size, changed, name = line.split("\t")
        out.append({"name": urllib.parse.unquote(name), "folder": kind == "d", "program": kind == "x", "size": int(size), "time": int(changed)})
    out.sort(key=lambda e: (not e["folder"], e["name"].lower()))
    show(args, out, "\n".join(f"{'' if e['folder'] else e['size']:>10}  {e['name']}{'/' if e['folder'] else ''}" for e in out))
    return 0


def cmd_get(args):
    """download a file or a folder"""
    path = args.path.rstrip("/")
    to = pathlib.Path(args.to or pathlib.PurePosixPath(path).name)
    if to.is_dir():
        to = to / pathlib.PurePosixPath(path).name
    try:
        files = {path: fetch(args, "get", path)}
    except LinkError as e:
        if "is not a file" not in str(e):
            raise
        files = {p: None for p in data_files(args, path + "/")}
    for name, data in files.items():
        target = to / name[len(path) + 1:] if name != path else to
        if not target.resolve().is_relative_to(to.resolve()):
            continue  # a strange name must not get out of the folder
        data = fetch(args, "get", name) if data is None else data
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        note(f"{target} ({len(data)} B)")
    return 0


def cmd_cat(args):
    """show a file"""
    for part in patient(request(args, "get", args.path)):
        sys.stdout.buffer.write(part)
    sys.stdout.buffer.flush()
    return 0


def cmd_rm(args):
    """delete a file or a folder"""
    fetch(args, "remove", args.path)
    return 0


def cmd_mv(args):
    """rename or move a file"""
    fetch(args, "move", args.path, args.to)
    return 0


def cmd_mkdir(args):
    """create a folder"""
    fetch(args, "mkdir", args.path)
    return 0


def png(picture, scale):
    lines = b""
    light, dark = b"\xb4\xc4\xa8", b"\x1c\x24\x1c"
    for y in range(HEIGHT):
        row = b"".join((dark if picture[23 * y + x // 8] & (0x80 >> x % 8) else light) * scale for x in range(WIDTH))
        lines += (b"\0" + row) * scale

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    head = struct.pack(">IIBBBBB", WIDTH * scale, HEIGHT * scale, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(lines)) + chunk(b"IEND", b"")


def cmd_screen(args):
    """save a picture of the display"""
    while args.follow:
        before, picture = picture if "picture" in locals() else None, fetch(args, "screen")
        if picture != before:
            print(json.dumps({"width": WIDTH, "height": HEIGHT, "data": picture.hex()}), flush=True)
        time.sleep(args.follow / 1000)
    picture = fetch(args, "screen")
    if args.json:
        print(json.dumps({"width": WIDTH, "height": HEIGHT, "data": picture.hex()}))
        return 0
    pathlib.Path(args.file).write_bytes(png(picture, args.scale))
    note(args.file)
    return 0


def cmd_key(args):
    """press a button of the brick"""
    fetch(args, "key", args.button, args.time)
    return 0


def cmd_watch(args):
    """show motors, sensors and the battery all the time"""
    data = b""
    r = request(args, "watch", args.interval)
    for part in patient(r):
        data += part
        try:
            state = json.loads(data)
        except ValueError:
            continue
        data = b""
        if args.json:
            print(json.dumps(state), flush=True)
            continue
        lines = [f"battery {state['battery']['percent']} %   program {state['program'] or '-'}"]
        for m in state["motors"]:
            lines.append(f"  {m['port']}  " + (f"{m['name']:<22} {m['position']:>8} deg {m['speed']:>6} deg/s" if "name" in m else "-"))
        for s in state["sensors"]:
            lines.append(f"  {s['port']}  " + (f"{s['name']:<22} {s['mode']}: {' '.join(map(str, s['values']))} {s['units']}" if "name" in s else "-"))
        if sys.stdout.isatty():
            print("\x1b[H\x1b[J", end="")
        print("\n".join(lines), flush=True)
        if args.once:
            r.cancel()
            return 0
    return 0


def cmd_exec(args):
    """run a command of the system"""
    return follow_program(request(args, "exec", " ".join(args.command)))


def cmd_logs(args):
    """messages of the system and its services"""
    return follow_program(request(args, "exec", "for f in /run/ev3/*.log; do echo \"== $f\"; tail -n 60 $f; done; echo == kernel; dmesg | tail -n 80"))


def cmd_shell(args):
    """a terminal on the brick"""
    size = os.get_terminal_size() if sys.stdout.isatty() else os.terminal_size((80, 24))
    r = request(args, "shell")
    r.send(f"stty cols {size.columns} rows {size.lines}; clear\n".encode())
    if not sys.stdin.isatty():
        forward_input(r)
        return follow_program(r)
    if sys.platform == "win32":
        import ctypes
        import msvcrt

        out = ctypes.windll.kernel32.GetStdHandle(-11)
        mode = ctypes.c_uint()
        ctypes.windll.kernel32.GetConsoleMode(out, ctypes.byref(mode))
        ctypes.windll.kernel32.SetConsoleMode(out, mode.value | 4)  # colors and cursor movement
        special = {"H": "\x1b[A", "P": "\x1b[B", "M": "\x1b[C", "K": "\x1b[D", "G": "\x1b[H", "O": "\x1b[F", "S": "\x1b[3~"}

        def read():
            while True:
                key = msvcrt.getwch()
                if key in "\0\xe0":
                    key = special.get(msvcrt.getwch(), "")
                try:
                    r.send(key.encode())
                except OSError:
                    return

        threading.Thread(target=read, daemon=True).start()
        return follow_program(r)
    import termios
    import tty

    before = termios.tcgetattr(0)
    tty.setraw(0)
    try:
        forward_input(r)
        return follow_program(r)
    finally:
        termios.tcsetattr(0, termios.TCSADRAIN, before)


def cmd_new(args):
    """create a project"""
    folder = templates.create(args.language, args.folder)
    note(f"{folder} is ready, start it with: ev3 run {args.folder}")
    return 0


def cmd_use(args):
    """choose the brick when more of them are connected"""
    settings = store.read("settings.json", {})
    settings["brick"] = None if args.name == "auto" else args.name
    store.write("settings.json", settings)
    return 0


def cmd_forget(args):
    """remove a brick from this computer"""
    for serial, b in store.bricks().items():
        if args.name.lower() in (serial.lower(), b.get("name", "").lower()):
            store.forget(serial)
            client.stop()
            return 0
    raise LinkError(f"{args.name} is not known")


def cmd_sdk(args):
    """show the folder with the API of all languages"""
    folder = build.sdk()
    show(args, {"path": str(folder), "java": str(folder / "java" / "bricked.jar"), "python": str(folder / "python"),
                "include": str(folder / "include")}, str(folder))
    return 0


def cmd_quit(_):
    """end the process in the background"""
    client.stop()
    return 0


def cmd_daemon(_):
    daemon.main(client.version())
    return 0


def parser():
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("-b", "--brick", help="name or serial number of the brick")
    common.add_argument("--json", action="store_true", help="output for other programs")
    common.add_argument("--wait", type=float, default=20, metavar="S", help="how long to look for the brick (20 s)")
    p = argparse.ArgumentParser(prog="ev3", description="Programs and files on an EV3 brick with Bricked OS. "
                                "The brick is found by itself on the USB cable, in the network or over Bluetooth.")
    p.add_argument("--version", action="version", version=__version__)
    commands = p.add_subparsers(dest="what", required=True, metavar="command")

    def add(name, function, *arguments):
        c = commands.add_parser(name, help=function.__doc__, description=function.__doc__, parents=[common])
        c.set_defaults(function=function)
        for names, options in arguments:
            c.add_argument(*names, **options)

    path = (["path"], {"nargs": "?", "default": ".", "help": "a file or a project, the current folder without it"})
    remote = (["path"], {})
    arguments = (["arguments"], {"nargs": argparse.REMAINDER, "help": "for the program"})
    detach = (["-d", "--detach"], {"action": "store_true", "help": "do not wait for the end"})
    no_input = (["--no-input"], {"action": "store_true", "help": "do not send the input of the keyboard"})
    report = (["--report"], {"metavar": "FILE", "help": "write the exit code and the files with data there, for editors"})
    kind = (["--console"], {"choices": ["dumb", "xterm"], "help": "kind of the terminal for the program, found automatically"})
    add("status", cmd_status, (["-f", "--follow"], {"action": "store_true"}), (["--all"], {"action": "store_true", "help": "also bricks that are not connected now"}))
    add("info", cmd_info)
    add("run", cmd_run, detach, no_input, report, kind, (["--debug"], {"type": int, "metavar": "PORT", "help": "wait for a Java debugger on this port of this computer"}),
        path, arguments)
    add("start", cmd_start, detach, no_input, report, kind, remote, arguments)
    add("attach", cmd_attach, no_input, report, kind)
    add("stop", cmd_stop)
    add("push", cmd_push, path, (["to"], {"nargs": "?", "help": "path on the brick, the file is sent as it is"}))
    add("build", cmd_build, path)
    add("new", cmd_new, (["language"], {"choices": templates.LANGUAGES}), (["folder"], {}))
    add("ls", cmd_ls, (["path"], {"nargs": "?", "default": ""}))
    add("get", cmd_get, remote, (["to"], {"nargs": "?"}))
    add("cat", cmd_cat, remote)
    add("rm", cmd_rm, remote)
    add("mv", cmd_mv, remote, (["to"], {}))
    add("mkdir", cmd_mkdir, remote)
    add("watch", cmd_watch, (["--interval"], {"type": int, "default": 200, "metavar": "MS"}), (["--once"], {"action": "store_true"}))
    add("screen", cmd_screen, (["file"], {"nargs": "?", "default": "ev3.png"}), (["--scale"], {"type": int, "default": 3}),
        (["--follow"], {"type": int, "metavar": "MS", "help": "print every new picture as JSON"}))
    add("key", cmd_key, (["button"], {"choices": ["up", "down", "left", "right", "enter", "back"]}),
        (["time"], {"nargs": "?", "type": int, "default": 80, "help": "in milliseconds"}))
    add("shell", cmd_shell)
    add("ssh", cmd_ssh, (["command"], {"nargs": argparse.REMAINDER}))
    add("reboot", cmd_reboot)
    add("off", cmd_off)
    add("rename", cmd_rename, (["name"], {}))
    add("update", cmd_update, (["file"], {"nargs": "?", "help": "a file .ev3update"}), (["--check"], {"action": "store_true", "help": "only look for a new version"}),
        (["--source"], {"metavar": "OWNER/NAME", "help": "set the project on GitHub with the releases"}), (["-y", "--yes"], {"action": "store_true"}),
        (["--force"], {"action": "store_true", "help": "also an older version or a low battery"}), (["--no-restart"], {"action": "store_true"}))
    add("java", cmd_java, (["path"], {"nargs": "?", "help": "folder or archive with a runtime, without it the right one is downloaded"}),
        (["--force"], {"action": "store_true", "help": "also when the brick has Java already"}))
    add("connect", cmd_connect, (["port"], {"type": int}))
    add("dap", cmd_dap)
    add("exec", cmd_exec, (["command"], {"nargs": argparse.REMAINDER}))
    add("logs", cmd_logs)
    add("use", cmd_use, (["name"], {"help": "name or serial number, auto for any brick"}))
    add("forget", cmd_forget, (["name"], {}))
    add("sdk", cmd_sdk)
    add("quit", cmd_quit)
    return p


def main():
    if sys.argv[1:] == ["daemon"]:
        return cmd_daemon(None)
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
    args = parser().parse_args()
    try:
        try:
            return args.function(args)
        except LinkError as e:
            if args.json:
                print(json.dumps({"error": str(e)}), flush=True)
            note(f"ev3: {e}")
            return 125
    except KeyboardInterrupt:
        return 130
    except OSError as e:
        note(f"ev3: {e}")
        return 125
