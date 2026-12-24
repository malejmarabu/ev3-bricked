"""Debugger for Python programs on the brick.

usage: debugger.py <port> <program> [arguments]

Waits for one connection on the port of the brick itself (ev3link passes it to the computer)
and talks in JSON lines that look like the Debug Adapter Protocol, see README.md.

It uses sys.monitoring: a line without a breakpoint is switched off in the interpreter after
it was seen once, so the program runs almost as fast as without a debugger.
"""
import sys

sys.path.pop(0)  # the folder of this file, the program has its own there

import json
import os
import socket
import threading
import types

mon = sys.monitoring
E = mon.events
TOOL = mon.DEBUGGER_ID
HERE = __file__
MAX_TEXT = 1000


class Stop:
    """A thread that stands"""

    def __init__(self, frames):
        self.frames = frames  # (frame, line), the newest first
        self.go = threading.Event()


class Step:
    def __init__(self, kind, frame, line):
        self.kind, self.frame, self.line = kind, frame, line


class Debugger:
    def __init__(self, port, program):
        self.program = os.path.abspath(program)
        self.folder = os.path.dirname(self.program) + os.sep
        self.breakpoints = {}  # file -> {line: breakpoint}
        self.codes = {}  # file -> code objects that were seen
        self.stops = {}  # thread -> Stop
        self.steps = {}  # thread -> Step
        self.pausing = False
        self.raised = self.uncaught = False
        self.values = []  # what the numbers of variables mean
        self.ready = threading.Event()
        self.lock = threading.RLock()
        self.sending = threading.Lock()
        self.entry = False
        self.alive = True
        server = socket.socket()
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind(("127.0.0.1", port))
        server.listen(1)
        self.sock, _ = server.accept()
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        server.close()
        self.reader = threading.Thread(target=self.read, daemon=True)

    # ---------------------------------------------------------------- the connection

    def send(self, **message):
        data = json.dumps(message, separators=(",", ":")).encode() + b"\n"
        try:
            with self.sending:
                self.sock.sendall(data)
        except OSError:
            pass

    def event(self, event, **body):
        self.send(event=event, body=body)

    def read(self):
        try:
            for line in self.sock.makefile("rb"):
                request = json.loads(line)
                try:
                    body = getattr(self, "do_" + request["command"])(request.get("arguments") or {})
                    self.send(id=request["id"], ok=True, body=body or {})
                except Exception as e:  # noqa: BLE001 - a wrong expression must not end the debugger
                    self.send(id=request["id"], ok=False, message=f"{type(e).__name__}: {e}")
        except (OSError, ValueError):
            pass
        # the computer is gone, the program goes on without it
        with self.lock:
            self.alive = False
            self.breakpoints.clear()
            self.raised = self.uncaught = self.pausing = False
            self.steps.clear()
            self.refresh()
        self.ready.set()
        for stop in list(self.stops.values()):
            stop.go.set()

    # ---------------------------------------------------------------- events of the interpreter

    def mine(self, code):
        return code.co_filename.startswith(self.folder)

    def know(self, code):
        """Remembers a code object and all that are inside of it."""
        found = self.codes.setdefault(code.co_filename, set())
        if code in found:
            return
        found.add(code)
        self.watch(code)
        for c in code.co_consts:
            if isinstance(c, types.CodeType):
                self.know(c)

    def watch(self, code):
        """Switches the events of lines on where they are needed."""
        wanted = bool(self.steps) or self.pausing
        if not wanted:
            lines = self.breakpoints.get(code.co_filename)
            wanted = bool(lines) and any(line in lines for _, _, line in code.co_lines())
        mon.set_local_events(TOOL, code, E.LINE if wanted else 0)

    def refresh(self):
        for codes in self.codes.values():
            for code in codes:
                self.watch(code)
        mon.set_events(TOOL, E.PY_START | (E.RAISE if self.raised else 0))
        mon.restart_events()

    def on_start(self, code, _):
        if code not in self.codes.get(code.co_filename, ()) and self.mine(code):
            with self.lock:
                self.know(code)
        return mon.DISABLE

    def on_line(self, code, line):
        me = threading.get_ident()
        if me == self.reader.ident:
            return None
        b = self.breakpoints.get(code.co_filename, {}).get(line)
        if not b and not self.steps and not self.pausing:
            return mon.DISABLE
        frame = sys._getframe(1)
        reason = None
        if b and self.hit(b, frame):
            reason = "breakpoint"
        elif self.pausing:
            reason = "pause"
        elif step := self.steps.get(me):
            if step.kind == "in":
                reason = "entry" if step.frame is None else "step" if frame is not step.frame or line != step.line else None
            elif frame is step.frame:
                reason = "step" if step.kind == "over" and line != step.line else None
            elif not self.inside(frame, step.frame):
                reason = "step"  # the function has ended
        if reason:
            self.stop(self.stack(frame), reason)
        return None

    @staticmethod
    def inside(frame, parent):
        while frame := frame.f_back:
            if frame is parent:
                return True
        return False

    def on_raise(self, code, _, error):
        if not self.mine(code) or threading.get_ident() == self.reader.ident or getattr(error, "_ev3_seen", False):
            return
        if isinstance(error, (StopIteration, GeneratorExit, SystemExit)):
            return
        try:
            error._ev3_seen = True  # only once, not in every function on its way
        except AttributeError:
            pass
        self.stop(self.stack(sys._getframe(1)), "exception", text=f"{type(error).__name__}: {error}")

    def hit(self, b, frame):
        try:
            if b["condition"] and not eval(b["condition"], frame.f_globals, frame.f_locals):
                return False
        except Exception as e:  # noqa: BLE001
            self.event("output", category="stderr", output=f"condition {b['text']}: {type(e).__name__}: {e}\n")
        b["count"] += 1
        if b["count"] < b["after"]:
            return False
        if not b["log"]:
            return True
        out = []
        for i, part in enumerate(b["log"]):
            if i % 2 == 0:
                out.append(part)
                continue
            try:
                out.append(str(eval(part, frame.f_globals, frame.f_locals)))
            except Exception as e:  # noqa: BLE001
                out.append(f"{type(e).__name__}: {e}")
        self.event("output", category="console", output="".join(out) + "\n")
        return False

    def stack(self, frame):
        frames = []
        while frame:
            if frame.f_code.co_filename != HERE:
                frames.append((frame, frame.f_lineno))
            frame = frame.f_back
        return frames

    def stop(self, frames, reason, **more):
        me = threading.get_ident()
        with self.lock:
            if not self.alive:
                return
            self.pausing = False
            self.steps.pop(me, None)
            self.refresh()
            stop = self.stops[me] = Stop(frames)
        self.event("stopped", reason=reason, threadId=me, allThreadsStopped=False, **more)
        stop.go.wait()

    # ---------------------------------------------------------------- requests

    def do_start(self, a):
        self.entry = a.get("stopOnEntry", False)
        self.ready.set()

    def do_setBreakpoints(self, a):
        file = a["file"]
        lines, out = {}, []
        possible = sorted(self.lines(file))
        for b in a["breakpoints"]:
            line = next((n for n in possible if n >= b["line"]), None)
            if line is None:
                out.append({"verified": False, "message": "there is no code on this line"})
                continue
            log = b.get("logMessage")
            digits = "".join(c for c in b.get("hitCondition") or "" if c.isdigit())
            text = (b.get("condition") or "").strip()
            try:
                condition = text and compile(text, "<condition>", "eval")
            except SyntaxError as e:
                out.append({"verified": False, "message": f"condition: {e.msg}"})
                continue
            lines[line] = {"condition": condition, "text": text, "after": int(digits or 0), "count": 0,
                           "log": log and [p for part in log.split("{") for p in part.split("}", 1)] if log and log.count("{") == log.count("}") else log and [log]}
            out.append({"verified": True, "line": line})
        with self.lock:
            self.breakpoints[file] = lines
            self.refresh()
        return {"breakpoints": out}

    def lines(self, file):
        def walk(code):
            yield from (line for _, _, line in code.co_lines() if line)
            for c in code.co_consts:
                if isinstance(c, types.CodeType):
                    yield from walk(c)

        with open(file, "rb") as f:
            return set(walk(compile(f.read(), file, "exec", dont_inherit=True)))

    def do_setExceptionBreakpoints(self, a):
        with self.lock:
            self.raised = "raised" in a["filters"]
            self.uncaught = "uncaught" in a["filters"]
            self.refresh()

    def do_threads(self, _):
        hidden = self.reader.ident
        return {"threads": [{"id": t.ident, "name": t.name} for t in threading.enumerate() if t.ident != hidden]}

    def do_stackTrace(self, a):
        stop = self.stops.get(a["threadId"])
        if not stop:
            return {"stackFrames": [], "totalFrames": 0}
        first = a.get("startFrame") or 0
        out = []
        for i, (frame, line) in enumerate(stop.frames[first : first + (a.get("levels") or 1000)], first):
            code = frame.f_code
            out.append({"id": self.number((a["threadId"], i)), "name": code.co_qualname, "line": line, "column": 1, "file": code.co_filename,
                        **({} if self.mine(code) else {"presentationHint": "subtle"})})
        return {"stackFrames": out, "totalFrames": len(stop.frames)}

    def number(self, value):
        self.values.append(value)
        return len(self.values)

    def frame(self, number):
        thread, i = self.values[number - 1]
        return self.stops[thread].frames[i][0]

    def do_scopes(self, a):
        f = self.frame(a["frameId"])
        scopes = []
        if f.f_locals is not f.f_globals:
            scopes.append({"name": "Locals", "presentationHint": "locals", "expensive": False, "variablesReference": self.number(("locals", f))})
        scopes.append({"name": "Globals", "expensive": bool(scopes), "variablesReference": self.number(("globals", f))})
        return {"scopes": scopes}

    def show(self, name, value):
        try:
            text = repr(value)
        except Exception as e:  # noqa: BLE001
            text = f"<{type(e).__name__}: {e}>"
        if len(text) > MAX_TEXT:
            text = text[:MAX_TEXT] + "…"
        simple = value is None or isinstance(value, (int, float, complex, str, bytes, type, types.ModuleType, types.FunctionType, types.BuiltinFunctionType))
        return {"name": str(name), "value": text, "type": type(value).__name__, "variablesReference": 0 if simple else self.number(("value", value))}

    def children(self, number):
        kind, value = self.values[number - 1]
        if kind in ("locals", "globals"):
            names = value.f_locals if kind == "locals" else value.f_globals
            return [(n, v) for n, v in list(names.items())
                    if kind == "locals" or not (n.startswith("__") or isinstance(v, (types.ModuleType, types.FunctionType, type, types.BuiltinFunctionType)))]
        if isinstance(value, dict):
            return [(repr(k), v) for k, v in list(value.items())]
        if isinstance(value, (list, tuple, set, frozenset, range)):
            return list(enumerate(value))
        out = list(getattr(value, "__dict__", {}).items())
        for c in type(value).__mro__:
            slots = c.__dict__.get("__slots__", ())
            for n in (slots,) if isinstance(slots, str) else slots:
                if hasattr(value, n) and n != "__dict__":
                    out.append((n, getattr(value, n)))
        return out

    def do_variables(self, a):
        first = a.get("start") or 0
        return {"variables": [self.show(n, v) for n, v in self.children(a["variablesReference"])[first : first + (a.get("count") or 500)]]}

    def do_setVariable(self, a):
        kind, holder = self.values[a["variablesReference"] - 1]
        name = a["name"]
        if kind in ("locals", "globals"):
            value = eval(a["value"], holder.f_globals, holder.f_locals)
            (holder.f_locals if kind == "locals" else holder.f_globals)[name] = value
        else:
            value = eval(a["value"], {})
            if isinstance(holder, dict):
                holder[next(k for k in holder if repr(k) == name)] = value
            elif isinstance(holder, list):
                holder[int(name)] = value
            else:
                setattr(holder, name, value)
        return self.show(name, value)

    def do_evaluate(self, a):
        if a.get("frameId"):
            f = self.frame(a["frameId"])
            names = f.f_globals, f.f_locals
        else:
            g = sys.modules["__main__"].__dict__
            names = g, g
        try:
            code = compile(a["expression"], "<console>", "eval")
        except SyntaxError:
            if a.get("context") != "repl":
                raise
            exec(compile(a["expression"], "<console>", "exec"), *names)
            return {"result": "", "variablesReference": 0}
        shown = self.show("", eval(code, *names))
        return {"result": shown["value"], "type": shown["type"], "variablesReference": shown["variablesReference"]}

    def resume(self, thread, step=None):
        with self.lock:
            stop = self.stops.pop(thread, None)
            if not stop:
                return
            if not self.stops:
                self.values.clear()
            if step:
                self.steps[thread] = Step(step, *stop.frames[0])
                self.refresh()
        stop.go.set()

    def do_continue(self, a):
        for thread in list(self.stops):
            self.resume(thread)
        return {"allThreadsContinued": True}

    def do_next(self, a):
        self.resume(a["threadId"], "over")

    def do_stepIn(self, a):
        self.resume(a["threadId"], "in")

    def do_stepOut(self, a):
        self.resume(a["threadId"], "out")

    def do_pause(self, _):
        with self.lock:
            self.pausing = True
            self.refresh()

    # ---------------------------------------------------------------- the program

    def ended(self, kind, error, trace):
        """An exception that nobody has caught"""
        if not self.uncaught or not self.alive or issubclass(kind, SystemExit) or getattr(error, "_ev3_seen", False):
            return
        frames = []
        while trace:
            if trace.tb_frame.f_code.co_filename != HERE:
                frames.append((trace.tb_frame, trace.tb_lineno))
            trace = trace.tb_next
        if frames:
            self.stop(frames[::-1], "exception", text=f"{kind.__name__}: {error}", description="An exception was not caught")

    def run(self):
        mon.use_tool_id(TOOL, "ev3")
        mon.register_callback(TOOL, E.PY_START, self.on_start)
        mon.register_callback(TOOL, E.LINE, self.on_line)
        mon.register_callback(TOOL, E.RAISE, self.on_raise)
        self.reader.start()
        self.event("initialized")
        self.ready.wait()

        module = types.ModuleType("__main__")
        module.__file__ = self.program
        module.__builtins__ = __builtins__
        sys.modules["__main__"] = module
        sys.path.insert(0, os.path.dirname(self.program))
        with open(self.program, "rb") as f:
            source = f.read()
        before = threading.excepthook

        def in_thread(a):
            self.ended(a.exc_type, a.exc_value, a.exc_traceback)
            before(a)

        threading.excepthook = in_thread
        try:
            code = compile(source, self.program, "exec", dont_inherit=True)
            if self.entry:
                self.steps[threading.get_ident()] = Step("in", None, 0)
            with self.lock:
                self.know(code)
                self.refresh()
            exec(code, module.__dict__)
        except SystemExit:
            raise
        except BaseException as e:
            trace = e.__traceback__
            self.ended(type(e), e, trace)
            while trace and trace.tb_frame.f_code.co_filename == HERE:  # the user does not know this file
                trace = trace.tb_next
            sys.excepthook(type(e), e.with_traceback(trace), trace)
            for t in threading.enumerate():
                if t is not threading.main_thread() and not t.daemon:
                    t.join()
            sys.exit(130 if isinstance(e, KeyboardInterrupt) else 1)


if __name__ == "__main__":
    port, sys.argv = int(sys.argv[1]), sys.argv[2:]
    Debugger(port, sys.argv[0]).run()
