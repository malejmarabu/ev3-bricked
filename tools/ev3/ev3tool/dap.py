"""ev3 dap: the debugger for editors, talks the Debug Adapter Protocol on standard input and output.

On the brick runs debugger.py for Python, the JVM itself for Java and gdbserver for C and C++.
"""

import json
import os
import pathlib
import queue
import re
import shlex
import struct
import subprocess
import sys
import threading
import time

from . import build, client, jdwp
from .link import LinkError

PORT = int(os.environ.get("EV3_DEBUG_PORT", 3019))  # on the brick itself, nobody from outside can reach it
STOP_MOTORS = "for m in /sys/class/tacho-motor/motor*/command; do echo stop > $m; done 2>/dev/null; true"


class Failed(Exception):
    pass


class Channel:
    """Messages of the Debug Adapter Protocol"""

    def __init__(self, source, target):
        self.source, self.target = source, target
        self.lock = threading.Lock()
        self.number = 0

    def read(self):
        size = 0
        while True:
            line = self.source.readline()
            if not line:
                return None
            if line in (b"\r\n", b"\n"):
                break
            if line.lower().startswith(b"content-length:"):
                size = int(line.split(b":")[1])
        data = self.source.read(size)
        return json.loads(data) if len(data) == size else None

    def send(self, message):
        with self.lock:
            self.number += 1
            data = json.dumps({"seq": self.number, **message}).encode()
            self.target.write(b"Content-Length: %d\r\n\r\n" % len(data) + data)
            self.target.flush()
            return self.number


class Socket:
    """A connection to a port of the brick"""

    def __init__(self, brick, alive, port=PORT, limit=60):
        # A big Java program needs several seconds before the JVM listens.
        end = time.monotonic() + limit
        while True:
            try:
                self.connection = client.Connection(port, brick, 5)
                return
            except LinkError as e:
                if not alive() or time.monotonic() > end:
                    raise LinkError(f"the debugger on the brick does not answer: {e}") from e
                time.sleep(0.15)

    def send(self, data):
        self.connection.send(data)

    def __iter__(self):
        return iter(self.connection)


# ---------------------------------------------------------------- Python


class Python:
    def __init__(self, adapter):
        self.adapter = adapter
        self.socket = Socket(adapter.brick, adapter.alive)
        self.answers, self.next = {}, 0
        self.lock = threading.Condition()
        self.closed = False
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        rest = b""
        try:
            for data in self.socket:
                *lines, rest = (rest + data).split(b"\n")
                for line in lines:
                    m = json.loads(line)
                    if "id" in m:
                        with self.lock:
                            self.answers[m["id"]] = m
                            self.lock.notify_all()
                    elif m["event"] != "initialized":
                        self.adapter.event(m["event"], m["body"])
        except (LinkError, ValueError):
            pass
        with self.lock:
            self.closed = True
            self.lock.notify_all()

    def ask(self, command, arguments):
        with self.lock:
            self.next += 1
            number = self.next
            try:
                self.socket.send(json.dumps({"id": number, "command": command, "arguments": arguments}).encode() + b"\n")
            except OSError as e:
                raise Failed("the program has ended") from e
            self.lock.wait_for(lambda: number in self.answers or self.closed, 30)
            answer = self.answers.pop(number, None)
        if not answer:
            raise Failed("the program has ended" if self.closed else "the debugger does not answer")
        if not answer["ok"]:
            raise Failed(answer["message"])
        return answer["body"]

    def handle(self, command, a):
        if command == "configurationDone":
            return self.ask("start", {"stopOnEntry": self.adapter.options.get("stopOnEntry", False)})
        if command == "setBreakpoints":
            remote = self.adapter.remote_of(a["source"])
            if not remote:
                return {"breakpoints": [{"verified": False, "message": "this file does not belong to the program"} for _ in a["breakpoints"]]}
            return self.ask(command, {"file": remote, "breakpoints": a["breakpoints"]})
        body = self.ask(command, a)
        if command == "stackTrace":
            for f in body["stackFrames"]:
                f["source"] = self.adapter.source_of(f.pop("file"))
        return body


# ---------------------------------------------------------------- Java


class Java:
    def __init__(self, adapter):
        self.adapter = adapter
        self.lock = threading.RLock()
        self.sources = {}  # package/File.java -> path on this computer
        for path in adapter.plan.sources:
            package = re.search(r"^\s*package\s+([\w.]+)\s*;", path.read_text(encoding="utf-8", errors="replace"), re.M)
            self.sources[(package[1].replace(".", "/") + "/" if package else "") + path.name] = str(path)
        self.wanted = {}  # package/File.java -> breakpoints
        self.active = {}  # number of a request -> breakpoint
        self.loaded = {}  # package/File.java -> classes
        self.steps, self.exceptions = [], []
        self.entry = None
        self.numbers = 0
        self.values = []
        self.suspends = 1  # it waits at the start
        self.calling = 0
        self.stopped = set()
        self.java = jdwp.Java(Socket(adapter.brick, adapter.alive), self.events)
        self.java.on_classes()

    def number(self, *value):
        self.values.append(value)
        return len(self.values)

    # ---- events

    def events(self, events, policy):
        try:
            with self.lock:
                self.handle_events(events, policy)
        except (jdwp.JavaError, LinkError, OSError):
            pass  # the program has ended

    def handle_events(self, events, policy):
        if policy != jdwp.ALL or any(e[0] == jdwp.VM_START for e in events):
            return
        if self.calling:  # a method that was called by the user
            return self.java.resume()
        self.suspends += 1
        reason = None
        for kind, request, thread, *more in events:
            if kind == jdwp.CLASS_PREPARE:
                self.prepared(more[0])
            elif kind == jdwp.BREAKPOINT and request == self.entry:
                reason = "entry", thread, {}
            elif kind == jdwp.BREAKPOINT and request in self.active and self.hit(self.active[request], thread):
                reason = "breakpoint", thread, {"hitBreakpointIds": [self.active[request]["id"]]}
            elif kind == jdwp.SINGLE_STEP and not reason:
                reason = "step", thread, {}
            elif kind == jdwp.EXCEPTION:
                error = more[1]
                text = jdwp.type_name(self.java.class_of_object(error).signature)
                for f, v in self.java.object_fields(error):
                    if f[1] == "detailMessage" and not v.is_null:
                        text += ": " + self.java.string(v)
                reason = "exception", thread, {"text": text}
        if not reason:
            self.suspends -= 1
            return self.java.resume()
        self.clear_steps()
        self.stopped.add(reason[1])
        self.adapter.event("stopped", {"reason": reason[0], "threadId": reason[1], "allThreadsStopped": True, **reason[2]})

    def clear_steps(self):
        for request in self.steps:
            self.java.clear(jdwp.SINGLE_STEP, request)
        self.steps.clear()

    def prepared(self, c):
        name = self.java.source_of(c)
        self.loaded.setdefault(name, []).append(c)
        for b in self.wanted.get(name, []):
            self.place(b, c)
        if self.adapter.options.get("stopOnEntry") and jdwp.type_name(c.signature) == self.adapter.plan.main_class and self.entry is None:
            for m in self.java.methods_of(c):
                if m.name == "main" and m.signature == "([Ljava/lang/String;)V":
                    lines = [n for _, n in self.java.line_table(c, m.number)]
                    self.entry = self.java.breakpoint(self.java.locations(c, lines[0])[1][0])

    def place(self, b, c):
        line, places = self.java.locations(c, b["line"])
        # the nearest line, another class of the same file could have a better one
        if not places or (b["placed"] and line >= b["placed"]):
            return
        for request in b["requests"]:
            self.java.clear(jdwp.BREAKPOINT, request)
            self.active.pop(request, None)
        b["requests"] = [self.java.breakpoint(p) for p in places]
        self.active.update((r, b) for r in b["requests"])
        if line != (b["placed"] or b["line"]):
            self.adapter.event("breakpoint", {"reason": "changed", "breakpoint": {"id": b["id"], "verified": True, "line": line}})
        b["placed"] = line

    def hit(self, b, thread):
        frame, location = self.java.frames(thread)[0]
        where = thread, frame, location
        if b["condition"]:
            try:
                value = self.evaluate(b["condition"], *where)
                if value.tag != "Z":
                    raise jdwp.JavaError("this is not a boolean")
                if not value.value:
                    return False
            except jdwp.JavaError as e:
                self.adapter.output(f"condition {b['condition']}: {e}\n", "stderr")
            frame, location = self.java.frames(thread)[0]  # a call makes the old number invalid
        b["count"] += 1
        if b["count"] < b["after"]:
            return False
        if not b["log"]:
            return True

        def fill(m):
            try:
                return self.java.show(self.evaluate(m[1], thread, *self.java.frames(thread)[0]))[0]
            except jdwp.JavaError as e:
                return str(e)

        self.adapter.output(re.sub(r"\{([^{}]+)\}", fill, b["log"]) + "\n", "console")
        return False

    def evaluate(self, text, thread, frame, location):
        self.calling += 1
        try:
            return jdwp.Expression(self.java, text, thread, frame, location).run()
        finally:
            self.calling -= 1

    # ---- requests

    def handle(self, command, a):
        method = getattr(self, "do_" + command, None)
        if not method:
            return {}
        try:
            with self.lock:
                return method(a) or {}
        except jdwp.JavaError as e:
            raise Failed(str(e)) from e

    def resume(self):
        self.values.clear()
        self.stopped.clear()
        while self.suspends:
            self.suspends -= 1
            self.java.resume()

    def do_configurationDone(self, _):
        self.resume()

    def do_setBreakpoints(self, a):
        path = a["source"].get("path", "")
        name = next((n for n, p in self.sources.items() if self.adapter.same(p, path)), None)
        for b in self.wanted.pop(name, []):
            for request in b["requests"]:
                self.java.clear(jdwp.BREAKPOINT, request)
                self.active.pop(request, None)
        if not name:
            return {"breakpoints": [{"verified": False, "message": "this file does not belong to the program"} for _ in a["breakpoints"]]}
        out = []
        for b in a["breakpoints"]:
            self.numbers += 1
            digits = re.sub(r"\D", "", b.get("hitCondition") or "")
            b = {"id": self.numbers, "line": b["line"], "condition": b.get("condition"), "log": b.get("logMessage"), "after": int(digits or 0),
                 "count": 0, "requests": [], "placed": 0}
            self.wanted.setdefault(name, []).append(b)
            for c in self.loaded.get(name, []):
                self.place(b, c)
            out.append({"id": b["id"], "verified": True, "line": b["placed"] or b["line"]})
        return {"breakpoints": out}

    def do_setExceptionBreakpoints(self, a):
        for request in self.exceptions:
            self.java.clear(jdwp.EXCEPTION, request)
        caught, uncaught = "raised" in a["filters"], "uncaught" in a["filters"]
        self.exceptions = [self.java.exceptions(c, u) for c, u in ((True, False), (False, True)) if (c and caught) or (u and uncaught)]

    def do_threads(self, _):
        hidden = {"Reference Handler", "Finalizer", "Signal Dispatcher", "Attach Listener"}
        return {"threads": [{"id": n, "name": name} for n, name in self.java.threads() if name not in hidden]}

    def do_stackTrace(self, a):
        thread = a["threadId"]
        frames = self.java.frames(thread) if self.suspends else []
        first = a.get("startFrame") or 0
        out = []
        for i, (_, location) in enumerate(frames[first : first + (a.get("levels") or 1000)], first):
            name = self.java.source_of(self.java.class_of(location[1]))
            mine = name in self.sources
            out.append({"id": self.number("frame", thread, i), "name": self.java.frame_name(location), "line": self.java.line_of(location), "column": 1,
                        "source": {"name": name.rpartition("/")[2], **({"path": self.sources[name]} if mine else {"presentationHint": "deemphasize"})},
                        **({} if mine else {"presentationHint": "subtle"})})
        return {"stackFrames": out, "totalFrames": len(frames)}

    def frame(self, number):
        _, thread, i = self.values[number - 1]
        return (thread, *self.java.frames(thread)[i])

    def do_scopes(self, a):
        where = self.frame(a["frameId"])
        scopes = [{"name": "Locals", "presentationHint": "locals", "expensive": False, "variablesReference": self.number("locals", a["frameId"])}]
        c = self.java.class_of(where[2][1])
        if any(f[3] & 8 for f in self.java.fields_of(c)):
            scopes.append({"name": "Static", "expensive": False, "variablesReference": self.number("static", c)})
        return {"scopes": scopes}

    def shown(self, name, value, thread, parent=None):
        text, kind, parts = self.java.show(value)
        return {"name": name, "value": text, "type": kind, "variablesReference": self.number("value", value, thread) if parts else 0}

    def do_variables(self, a):
        kind, what, *more = self.values[a["variablesReference"] - 1]
        thread = more[0] if more else None
        first, count = a.get("start") or 0, a.get("count") or 100
        if kind == "locals":
            where = self.frame(what)
            thread = where[0]
            this = self.java.this(*where[:2])
            pairs = ([("this", this)] if this else []) + [(n, v) for n, _, _, v in self.java.variables(*where)]
        elif kind == "static":
            pairs = [(f[1], v) for f, v in self.java.static_fields(what)]
        else:
            self.calling += 1
            try:
                pairs = self.java.children(what, thread, first, count)
            finally:
                self.calling -= 1
        return {"variables": [self.shown(n, v, thread) for n, v in pairs]}

    def do_setVariable(self, a):
        kind, what, *more = self.values[a["variablesReference"] - 1]
        thread = more[0] if more else next(iter(self.stopped), None)
        where = self.frame(what) if kind == "locals" else (thread, *self.java.frames(thread)[0])
        value = self.evaluate(a["value"], *where)
        target = jdwp.Expression(self.java, a["name"], *(self.frame(what) if kind == "locals" else where))
        if kind == "value":
            target.tokens.clear()
            name = a["name"]
            if name.startswith("["):
                if what.tag != "[":
                    raise Failed("only elements of arrays can be changed here")
                target.element(what, jdwp.Value("I", int(name[1:-1])))
            else:
                target.field(what, name)
        elif kind == "static":
            target.static(what, a["name"])
        else:
            target.first()
        if not target.store:
            raise Failed("this cannot be changed")
        target.store(value)
        return self.shown(a["name"], value, thread)

    def do_evaluate(self, a):
        if not a.get("frameId"):
            raise Failed("the program runs")
        where = self.frame(a["frameId"])
        value = self.shown("", self.evaluate(a["expression"], *where), where[0])
        return {"result": value["value"], "type": value["type"], "variablesReference": value["variablesReference"]}

    def do_continue(self, _):
        self.resume()
        return {"allThreadsContinued": True}

    def step(self, a, depth):
        self.clear_steps()
        self.steps.append(self.java.step(a["threadId"], depth))
        self.resume()

    def do_next(self, a):
        self.step(a, 1)

    def do_stepIn(self, a):
        self.step(a, 0)

    def do_stepOut(self, a):
        self.step(a, 2)

    def do_pause(self, a):
        self.java.suspend()
        self.suspends += 1
        threads = self.java.threads()
        thread = next((n for n, name in threads if name == "main"), threads[0][0])
        self.adapter.event("stopped", {"reason": "pause", "threadId": thread, "allThreadsStopped": True})


# ---------------------------------------------------------------- C and C++


def find_gdb():
    """The command of gdb and a function for its paths"""
    for name in filter(None, (os.environ.get("EV3_GDB"), "gdb-multiarch", "arm-linux-gnueabi-gdb")):
        try:
            return build.find_tool(name)
        except LinkError:
            pass
    raise LinkError("C and C++ programs need gdb-multiarch. Install it, in Windows into WSL: sudo apt install gdb-multiarch")


# Shows std::string, std::vector and others as values. It is a part of gcc, without it gdb only shows their insides.
PRINTERS = "python import sys; sys.path.insert(0, '/usr/share/gcc/python'); import libstdcxx.v6 as v; v.register_libstdcxx_printers(None)"


class Gdb:
    """gdb has the Debug Adapter Protocol inside, so most messages only pass through."""

    def __init__(self, adapter):
        self.adapter = adapter
        command, self.convert = find_gdb()
        plan = adapter.plan
        self.paths = {self.convert(p): str(p) for p in plan.sources}
        self.answers = {}
        self.lock = threading.Condition()
        self.closed = self.started = False
        self.process = subprocess.Popen(
            [*command, "-q", "-nx", "-iex", "set sysroot /none", "-iex", "set auto-load off", "-iex", "set debuginfod enabled off", "-iex", PRINTERS, "-i", "dap"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.channel = Channel(self.process.stdout, self.process.stdin)
        threading.Thread(target=self.read, daemon=True).start()
        self.ask("initialize", {"adapterID": "ev3", "linesStartAt1": True, "columnsStartAt1": True, "pathFormat": "path"})
        # gdb talks with gdbserver through this program
        base = client.archive()
        tool = [self.convert(sys.executable), str(base if base.is_file() else base / "ev3tool" / "__main__.py")]
        pipe = [*tool, "connect", str(PORT), *(["--brick", adapter.brick] if adapter.brick else [])]
        self.attach = threading.Thread(target=self.attached, args=({
            "program": self.convert(plan.symbols), "target": "| " + " ".join(map(shlex.quote, pipe))},), daemon=True)
        self.problem = None
        self.attach.start()

    def attached(self, arguments):
        try:
            self.ask("attach", arguments, 90)
        except Failed as e:
            self.problem = str(e)
            self.adapter.output(f"gdb: {e}\n", "stderr")

    def local(self, source):
        if source and source.get("path"):
            path = source["path"]
            drive = re.match(r"/mnt/([a-z])/(.*)", path)
            source["path"] = self.paths.get(path) or (f"{drive[1].upper()}:\\" + drive[2].replace("/", "\\") if drive and sys.platform == "win32" else path)
        return source

    def read(self):
        while True:
            try:
                m = self.channel.read()
            except (OSError, ValueError):
                m = None
            if m is None:
                break
            if m["type"] == "response":
                with self.lock:
                    self.answers[m["request_seq"]] = m
                    self.lock.notify_all()
            elif m["type"] == "event":
                body = m.get("body") or {}
                if m["event"] == "stopped" and (not self.started or body.get("reason") == "attach"):
                    continue  # before the first instruction, it can come after the answer to attach
                if m["event"] in ("stopped", "continued", "thread", "breakpoint"):
                    if m["event"] == "breakpoint":
                        self.local(body.get("breakpoint", {}).get("source"))
                    self.adapter.event(m["event"], body)
        with self.lock:
            self.closed = True
            self.lock.notify_all()

    def ask(self, command, arguments, limit=60):
        try:
            number = self.channel.send({"type": "request", "command": command, "arguments": arguments})
        except OSError as e:
            raise Failed("gdb has ended") from e
        with self.lock:
            self.lock.wait_for(lambda: number in self.answers or self.closed, limit)
            m = self.answers.pop(number, None)
        if not m:
            raise Failed("gdb has ended" if self.closed else "gdb does not answer")
        if not m["success"]:
            error = (m.get("body") or {}).get("error") or {}
            raise Failed(error.get("format") or m.get("message") or "gdb: error")
        return m.get("body") or {}

    def handle(self, command, a):
        if command == "setBreakpoints":
            a = {**a, "source": {**a["source"], "path": self.convert(a["source"].get("path", ""))}}
        elif command == "setExceptionBreakpoints":
            a = {"filters": ["throw"] if "raised" in a["filters"] else []}
        elif command == "configurationDone":
            self.ask(command, a)
            self.attach.join(90)
            if self.problem:
                raise Failed(self.problem)
            self.started = True
            thread = (self.ask("threads", {}).get("threads") or [{"id": 1}])[0]["id"]
            if self.adapter.options.get("stopOnEntry"):
                self.ask("evaluate", {"expression": "tbreak main", "context": "repl"})
            return self.ask("continue", {"threadId": thread})
        body = self.ask(command, a)
        if command == "stackTrace":
            for f in body.get("stackFrames", []):
                self.local(f.get("source"))
        elif command == "setBreakpoints":
            for b in body.get("breakpoints", []):
                self.local(b.get("source"))
        return body

    def close(self):
        try:
            self.process.stdin.close()
            self.process.wait(2)
        except (OSError, subprocess.TimeoutExpired):
            self.process.kill()


# ---------------------------------------------------------------- the editor


class Adapter:
    def __init__(self, source, target):
        self.channel = Channel(source, target)
        self.options = {}
        self.brick = None
        self.plan = self.program = self.backend = None
        self.home = ""
        self.files = {}  # path on the brick -> path here
        self.library = []
        self.paused = False
        self.over = threading.Event()
        self.work = queue.Queue()

    def event(self, event, body=None):
        if event == "stopped":
            self.paused = True
            if self.options.get("stopMotors"):
                threading.Thread(target=self.stop_motors, daemon=True).start()
        elif event == "continued":
            self.paused = False
        self.channel.send({"type": "event", "event": event, "body": body or {}})

    def stop_motors(self):
        try:
            client.Request("exec", STOP_MOTORS, brick=self.brick).read()
        except (LinkError, OSError) as e:
            if self.alive() and "lost" not in str(e):
                self.output(f"the motors were not stopped: {e}\n", "stderr")

    def output(self, text, category="stdout"):
        self.event("output", {"category": category, "output": text})

    def alive(self):
        return not self.over.is_set()

    @staticmethod
    def same(a, b):
        return os.path.normcase(os.path.abspath(a)) == os.path.normcase(os.path.abspath(b))

    def remote_of(self, source):
        if source.get("sourceReference"):
            return self.library[source["sourceReference"] - 1]
        return next((r for r, p in self.files.items() if self.same(p, source.get("path", ""))), None)

    def source_of(self, remote):
        name = remote.rpartition("/")[2]
        if remote in self.files:
            return {"name": name, "path": self.files[remote]}
        if not remote.startswith("/"):
            return {"name": name, "presentationHint": "deemphasize"}
        if remote not in self.library:  # the editor can read it from the brick
            self.library.append(remote)
        return {"name": name, "sourceReference": self.library.index(remote) + 1, "presentationHint": "deemphasize"}

    # ---- the program

    def launch(self, a):
        from . import cli

        self.options = a
        self.brick = a.get("brick") or None
        debug = not a.get("noDebug")
        program = a.get("program")
        if not program:
            raise Failed("\"program\" is missing")
        plan = self.plan = build.prepare(program, debug=debug)
        if debug and plan.kind is None:
            raise Failed("Only Python, Java, C and C++ can be debugged. A MicroPython program can be when its first line is #!/usr/bin/python3."
                         if plan.main.endswith(".py") else "This program cannot be debugged, start it without the debugger.")
        if debug and plan.kind == "cpp":
            find_gdb()
        args = [str(x) for x in a.get("args") or []]
        settings = type("Options", (), {"brick": self.brick, "wait": a.get("wait", 20)})
        cli.upload(settings, plan)
        self.home = json.loads(client.Request("info", brick=self.brick).read())["home"]
        self.files = {f"{self.home}/{remote}": str(local) for local, remote, _ in plan.files if local.suffix == ".py"}
        self.settings = settings
        try:
            self.before = cli.data_files(settings, plan.main)
        except LinkError:
            self.before = None
        if debug:
            self.program = client.Request("debug", PORT, plan.main, *args, brick=self.brick)
        else:
            self.program = client.Program(plan.main, *args, brick=self.brick, terminal="dumb",
                                          lost=lambda: self.output("the connection is lost, the program goes on. Looking for the brick.\n", "console"),
                                          found=lambda: self.output("the brick is connected again\n", "console"))
        self.brick = self.program.brick if not self.brick else self.brick
        print(f"{plan.main} runs on {self.program.brick} ({self.program.transport})", file=sys.stderr, flush=True)
        self.event("process", {"name": plan.main, "startMethod": "launch", "isLocalProcess": False})
        threading.Thread(target=self.follow, daemon=True).start()
        if debug:
            self.backend = {"python": Python, "java": Java, "cpp": Gdb}[plan.kind](self)
        self.event("initialized")

    # what the servers of the debuggers say, it is not from the program
    NOISE = re.compile(r"^(Listening for transport dt_socket at address: \d+|Process .+ created; pid = \d+|Listening on port \d+|Remote debugging from host .*|"
                       r"(?:\r?\n)?Child (?:exited with status (\d+)|terminated with signal = 0x([0-9a-f]+).*))\r?\n", re.M)

    def follow(self):
        import codecs

        decoder = codecs.getincrementaldecoder("utf-8")("replace")
        debug = not self.options.get("noDebug")
        code = None
        child = None  # gdbserver itself always ends with 0
        try:
            for data in self.program:
                text = decoder.decode(data)
                if debug:
                    for m in self.NOISE.finditer(text):
                        child = int(m[2]) if m[2] else 128 + int(m[3], 16) if m[3] else child
                    text = self.NOISE.sub("", text)
                if text:
                    self.output(text)
            code = int(self.program.result or 0) or child or 0
        except LinkError as e:
            text = "the brick is not connected any more, it was switched off or is too far" if "lost" in str(e) else f"ev3: {e}"
            self.output(text + "\n", "console")
        self.over.set()
        if code is not None:
            self.output(f"the program has ended ({code})\n", "console")
            from . import cli

            if files := cli.written(self.settings, self.plan.main, self.before):
                self.output(f"it has written {', '.join(files[:5])}\n", "console")
                self.event("ev3.data", {"files": files, "brick": self.brick})
        self.event("exited", {"exitCode": code if code is not None else 1})
        self.event("terminated")

    # ---- requests

    CAPABILITIES = {
        "supportsConfigurationDoneRequest": True, "supportsTerminateRequest": True, "supportsConditionalBreakpoints": True,
        "supportsHitConditionalBreakpoints": True, "supportsLogPoints": True, "supportsSetVariable": True, "supportsEvaluateForHovers": True,
        "supportsDelayedStackTraceLoading": True,
        "exceptionBreakpointFilters": [
            {"filter": "uncaught", "label": "Uncaught exceptions", "default": True},
            {"filter": "raised", "label": "All exceptions of the program", "default": False}],
    }

    def handle(self, command, a):
        if command == "initialize":
            return self.CAPABILITIES
        if command == "launch":
            return self.launch(a)
        if command in ("terminate", "disconnect"):
            if self.program and self.alive():
                self.program.cancel()
                self.over.wait(5)
            elif command == "terminate" and not self.program:
                self.event("terminated")
            return {}
        if command == "source":
            path = self.library[a["sourceReference"] - 1]
            return {"content": client.Request("get", path, brick=self.brick).read().decode("utf-8", "replace"), "mimeType": "text/x-python"}
        if command == "evaluate" and a.get("context") == "repl" and not self.paused:
            if self.program and self.alive():  # a line for the program
                self.program.send(a["expression"].encode() + b"\n")
                return {"result": "", "variablesReference": 0}
            raise Failed("no program runs")
        if not self.backend:
            return {"breakpoints": [{"verified": False} for _ in a.get("breakpoints", [])], "threads": [], "stackFrames": [], "scopes": [], "variables": []}
        if command in ("continue", "next", "stepIn", "stepOut"):
            self.paused = False
        return self.backend.handle(command, a)

    def answer(self, m):
        command = m["command"]
        more = {}
        try:
            body = self.handle(command, m.get("arguments") or {})
            more = {"success": True, "body": body or {}}
        except (Failed, LinkError, OSError, jdwp.JavaError, KeyError, IndexError, struct.error) as e:
            text = str(e) if isinstance(e, (Failed, LinkError, jdwp.JavaError, OSError)) else f"{type(e).__name__}: {e}"
            more = {"success": False, "message": text, "body": {"error": {"id": 1, "format": text.replace("{", "(").replace("}", ")"), "showUser": command == "launch"}}}
        self.channel.send({"type": "response", "request_seq": m["seq"], "command": command, **more})
        if command == "launch" and not more["success"]:
            if self.program and self.alive():
                self.program.cancel()
            self.event("terminated")

    def loop(self):
        """Everything in order, only the start is long and must not stop the end."""

        def worker():
            while True:
                self.answer(self.work.get())

        threading.Thread(target=worker, daemon=True).start()
        while True:
            m = self.channel.read()
            if m is None:
                break
            if m.get("type") != "request":
                continue
            if m["command"] in ("launch", "terminate", "disconnect", "pause"):
                t = threading.Thread(target=self.answer, args=(m,), daemon=True)
                t.start()
                if m["command"] == "disconnect":
                    t.join(8)
                    break
            else:
                self.work.put(m)
        if self.program and self.alive():
            self.program.cancel()
            self.over.wait(3)
        if isinstance(self.backend, Gdb):
            self.backend.close()


def main():
    # Compilers and messages of the tool write to the normal outputs, the editor shows them.
    target = os.fdopen(os.dup(1), "wb")
    out, into = os.pipe()
    os.dup2(into, 1)
    os.dup2(into, 2)
    os.close(into)
    sys.stderr = open(2, "w", encoding="utf-8", errors="replace", closefd=False, buffering=1)
    sys.stdout = sys.stderr
    adapter = Adapter(sys.stdin.buffer, target)

    def messages():
        while data := os.read(out, 65536):
            adapter.output(data.decode("utf-8", "replace"), "console")

    threading.Thread(target=messages, daemon=True).start()
    adapter.loop()
    os._exit(0)  # threads that still wait for the brick must not hold it
