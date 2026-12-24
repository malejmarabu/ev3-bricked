"""Tests the debugger for editors (ev3 dap) with ev3link on this computer, without a brick.

usage: test_debug.py <ev3link for this computer> <ev3.pyz> [python] [java] [gone]

Another ev3link, for example in an emulator: EV3_ADDRESS=usb=<address> test_debug.py - <ev3.pyz> python java cpp
A real brick, the one that is connected: EV3_TEST_REAL=1 test_debug.py - <ev3.pyz> python java
"""
import atexit
import json
import os
import pathlib
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time

link, tool = sys.argv[1], os.path.abspath(sys.argv[2])
here = pathlib.Path(__file__).resolve().parent
tmp = pathlib.Path(tempfile.mkdtemp())
for d in ("run", "programs", "home", "src", "brick/bin"):
    (tmp / d).mkdir(parents=True)
real = bool(os.environ.get("EV3_TEST_REAL"))
env = dict(os.environ) if real else {**os.environ, "EV3_HOME": str(tmp / "home")}
limit = float(os.environ.get("EV3_TEST_WAIT", 25))
fails = 0


def check(ok, text, detail=""):
    global fails
    print(("ok    " if ok else "FAIL  ") + text + ("" if ok else f": {detail}"), flush=True)
    fails += not ok


if link != "-":
    (tmp / "brick/bin/jrun").write_text('#!/bin/sh\nagent="$1"; shift\nexec java "$agent" "$@"\n')
    (tmp / "brick/bin/jrun").chmod(0o755)
    port = 24017 + 10 * ("java" in sys.argv)
    env["EV3_DEBUG_PORT"] = str(port + 2)
    env["EV3_ADDRESS"] = f"usb=127.0.0.1:{port + 1}"
    server = subprocess.Popen([os.path.abspath(link)], stderr=open(tmp / "link.log", "w"), env={
        **env, "EV3LINK_RUN": str(tmp / "run"), "EV3LINK_KEYS": str(tmp / "keys"), "EV3LINK_HOME": str(tmp / "programs"), "EV3LINK_INTERFACE": "lo",
        "EV3LINK_PORT": str(port), "BRICKED_HOME": str(tmp / "brick"), "EV3LINK_DEBUGGER": str(here.parent / "system/ev3link/debugger.py")})


@atexit.register
def clean():
    if not real:
        subprocess.run([sys.executable, tool, "quit"], env=env)
    if link != "-":
        server.kill()
    shutil.rmtree(tmp, ignore_errors=True)


class Editor:
    def __init__(self):
        self.process = subprocess.Popen([sys.executable, tool, "dap"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env, cwd=tmp / "src")
        self.events, self.answers, self.number, self.output = queue.Queue(), {}, 0, ""
        self.new = threading.Condition()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        while head := self.process.stdout.readline():
            self.process.stdout.readline()
            m = json.loads(self.process.stdout.read(int(head.split(b":")[1])))
            if m["type"] == "response":
                with self.new:
                    self.answers[m["request_seq"]] = m
                    self.new.notify_all()
            elif m["event"] == "output":
                self.output += m["body"]["output"]
            else:
                self.events.put(m)

    def start(self, command, **arguments):
        self.number += 1
        data = json.dumps({"seq": self.number, "type": "request", "command": command, "arguments": arguments}).encode()
        self.process.stdin.write(b"Content-Length: %d\r\n\r\n" % len(data) + data)
        self.process.stdin.flush()
        return self.number

    def answer(self, number):
        with self.new:
            assert self.new.wait_for(lambda: number in self.answers, limit), f"no answer {number}: {self.output}"
            return self.answers.pop(number)

    def ask(self, command, **arguments):
        m = self.answer(self.start(command, **arguments))
        if not m["success"] and os.environ.get("EV3_TEST_DEBUG"):
            print(command, m["message"], self.output)
        return m["body"] if m["success"] else {"error": m["message"]}

    def wait(self, *names):
        while True:
            try:
                m = self.events.get(timeout=limit)
            except queue.Empty:
                raise AssertionError(f"no event {names}: {self.output} {self.answers}") from None
            if m["event"] in names:
                return m["body"]

    def debug(self, program, breakpoints, filters=("uncaught",), **more):
        self.ask("initialize", adapterID="ev3")
        launch = self.start("launch", program=str(program), **more)
        self.wait("initialized")
        out = [self.ask("setBreakpoints", source={"path": str(f)}, breakpoints=b)["breakpoints"] for f, b in breakpoints.items()]
        self.ask("setExceptionBreakpoints", filters=list(filters))
        self.ask("configurationDone")
        assert self.answer(launch)["success"]
        return out

    def stopped(self):
        """reason, line and names of the newest frame"""
        s = self.wait("stopped", "terminated")
        if "threadId" not in s:
            return None, None, None
        self.thread, self.reason = s["threadId"], s
        self.frames = self.ask("stackTrace", threadId=self.thread)["stackFrames"]
        return s["reason"], self.frames[0]["line"], self.frames[0]["name"].split("(")[0]

    def variables(self, number=None):
        number = number or self.ask("scopes", frameId=self.frames[0]["id"])["scopes"][0]["variablesReference"]
        return {v["name"]: v for v in self.ask("variables", variablesReference=number)["variables"]}

    def value(self, text):
        r = self.ask("evaluate", expression=text, frameId=self.frames[0]["id"], context="watch")
        return r.get("result", r.get("error"))

    def go(self, command="continue"):
        self.ask(command, threadId=self.thread)

    def end(self):
        code = self.wait("exited")["exitCode"]
        self.ask("disconnect")
        self.process.wait(10)
        return code


def python():
    robot = tmp / "src" / "robot"
    robot.mkdir()
    (robot / "ev3.json").write_text('{"name": "robot", "main": "main.py"}')
    (robot / "part.py").write_text("def add(a, b):\n    c = a + b\n    return c\n")
    main = robot / "main.py"
    main.write_text("""import part, time
def work(n):
    total = 0
    for i in range(n):
        total = part.add(total, i)
    return total
data = {"a": [1, 2]}
print("result", work(5), flush=True)
word = input()
print("word", word, flush=True)
while True:
    time.sleep(0.05)
    if word == "end": break
raise ValueError("bad")
""")
    e = Editor()
    b = e.debug(main, {main: [{"line": 5, "condition": "i == 2"}, {"line": 6, "logMessage": "total={total}"}], robot / "part.py": [], tmp / "none.py": [{"line": 1}]},
                stopOnEntry=True)
    check([x["verified"] for x in b[0]] == [True, True] and not b[2][0]["verified"], "Python: breakpoints", b)
    check(e.stopped()[:2] == ("entry", 1), "Python: stops at the start", e.reason)
    e.go()
    check(e.stopped() == ("breakpoint", 5, "work") and e.value("i * 10") == "20", "Python: a condition", (e.reason, e.frames))
    check(e.frames[0]["source"]["path"] == str(main), "Python: source on this computer", e.frames[0])
    r = e.ask("setVariable", variablesReference=e.ask("scopes", frameId=e.frames[0]["id"])["scopes"][0]["variablesReference"], name="total", value="100")
    check(e.variables()["total"]["value"] == "100", "Python: a variable is changed", r)
    e.go("stepIn")
    check(e.stopped() == ("step", 2, "add") and e.frames[0]["source"]["name"] == "part.py", "Python: step into another file", e.frames)
    e.go("next")
    check(e.stopped()[1] == 3 and e.value("c") == "102", "Python: step over", e.frames)
    e.go("stepOut")
    check(e.stopped()[2] == "work", "Python: step out", e.frames)
    check("ZeroDivisionError" in e.value("1/0"), "Python: a wrong expression")
    e.go()
    time.sleep(1)
    check("total=109" in e.output and "result 109" in e.output, "Python: a logpoint and output", e.output)
    e.ask("evaluate", expression="hello", context="repl")
    time.sleep(1)
    check("word hello" in e.output, "Python: input from the console", e.output)
    e.start("pause", threadId=e.thread)
    check(e.stopped()[0] == "pause", "Python: pause")
    e.ask("evaluate", expression="word = 'end'", context="repl", frameId=e.frames[-1]["id"])
    e.go()
    check(e.stopped()[:2] == ("exception", 14) and e.reason["text"] == "ValueError: bad", "Python: an exception", e.reason)
    e.go()
    check(e.end() == 1 and "debugger.py" not in e.output and "ValueError: bad" in e.output, "Python: end", e.output)

    (tmp / "src" / "m.py").write_text("#!/usr/bin/micropython\nprint(1)\n")
    e = Editor()
    e.ask("initialize")
    r = e.ask("launch", program=str(tmp / "src" / "m.py"))
    check("MicroPython" in r.get("error", ""), "MicroPython is refused", r)
    e = Editor()
    e.debug(main, {}, noDebug=True)
    e.ask("evaluate", expression="end", context="repl")
    check(e.end() == 1 and "word end" in e.output, "Python: without the debugger", e.output)
    e = Editor()
    e.debug(main, {})
    e.ask("terminate")
    check(e.end() != 0, "Python: stopped by the editor")


def java():
    f = tmp / "src" / "Robot.java"
    f.write_text("""import java.util.*;
public class Robot {
    enum Mode { SLOW, FAST }
    static int count = 3;
    private final String name;
    private int[] speeds = {1, 2, 3};
    Mode mode = Mode.FAST;
    Robot(String name) { this.name = name; }
    int add(int a, long b) {
        int c = (int) (a + b);
        return c;
    }
    boolean fast() { return mode == Mode.FAST; }
    public static void main(String[] args) throws Exception {
        Robot r = new Robot("ev3");
        List<String> list = new ArrayList<>(Arrays.asList("x", "y"));
        Map<String, Integer> map = new TreeMap<>();
        map.put("k", 7);
        int sum = 0;
        for (int i = 0; i < 5; i++) {
            sum = r.add(sum, i);
        }
        System.out.println("sum " + sum + args.length);
        Runnable run = () -> {
            System.out.println("lambda");
        };
        run.run();
        boolean on = true;
        while (on) Thread.sleep(20);
        throw new IllegalStateException("bad");
    }
}
""")
    e = Editor()
    e.debug(f, {f: [{"line": 20 + 1, "condition": "i == 2 && r.name.length() == 3"}, {"line": 23, "logMessage": "sum={sum}"}, {"line": 25}]}, stopOnEntry=True, args=["p"])
    check(e.stopped() == ("entry", 15, "Robot.main"), "Java: stops at the start", (e.reason, e.frames))
    e.go()
    check(e.stopped()[:2] == ("breakpoint", 21), "Java: a condition", (e.reason, e.frames, e.output))
    for text, wanted in {"i": "2", "sum + 1.5": "2.5", "r.speeds[i]": "3", "r.speeds.length * 2 - 1": "5", "Robot.count": "3", "r.fast() ? 'a' : 'b'": "'a'", '"n=" + r.name + i': '"n=ev32"',
                         "r.mode == Mode.FAST": "true", "list.get(1)": '"y"', "map.size() > 0 || r.nothing": "true", "Math.max(i, 9L)": "9", "7 / 2 + (7 % 4)": "6", "-7 / 2": "-3",
                         "r.add(i, 40)": "42", "0xff >> 4": "15", "!r.fast()": "false", "map.get(\"k\") + 1": "8", "r.nothing": "there is no field nothing", "1 / 0": "java.lang.ArithmeticException: / by zero"}.items():
        got = e.value(text)
        check(got == wanted, f"Java: {text}", got)
    v = e.variables()
    check(v["list"]["value"] == "ArrayList size = 2" and [x["value"] for x in e.variables(v["list"]["variablesReference"]).values()] == ['"x"', '"y"'], "Java: a list", v)
    check({n: x["value"] for n, x in e.variables(v["map"]["variablesReference"]).items()} == {'"k"': "7"}, "Java: a map", v["map"])
    r = e.variables(v["r"]["variablesReference"])
    check(r["mode"]["value"] == "FAST" and r["speeds"]["value"] == "int[3] {1, 2, 3}" and r["name"]["value"] == '"ev3"', "Java: fields", r)
    r = e.ask("setVariable", variablesReference=e.ask("scopes", frameId=e.frames[0]["id"])["scopes"][0]["variablesReference"], name="sum", value="50 * 2")
    check(e.value("sum") == "100", "Java: a variable is changed", r)
    e.go("stepIn")
    check(e.stopped() == ("step", 10, "Robot.add") and e.value("this.name") == '"ev3"', "Java: step into", e.frames)
    e.go("next")
    check(e.stopped()[1] == 11 and e.value("c") == "102", "Java: step over", e.frames)
    e.go("stepOut")
    check(e.stopped()[2] == "Robot.main", "Java: step out", e.frames)
    e.go()
    check(e.stopped()[:2] == ("breakpoint", 25) and "sum=109" in e.output and "sum 1091" in e.output, "Java: a lambda and a logpoint", (e.reason, e.output))
    e.go()
    time.sleep(0.7)
    e.start("pause", threadId=e.thread)
    check(e.stopped()[0] == "pause", "Java: pause", e.frames)
    main = next(x for x in e.frames if x["name"] == "Robot.main")
    r = e.ask("evaluate", expression="on = false", frameId=main["id"])
    e.go()
    check(e.stopped()[:2] == ("exception", 30) and e.reason["text"] == "java.lang.IllegalStateException: bad", "Java: an exception", (e.reason, r))
    e.go()
    check(e.end() == 1 and "Listening for" not in e.output, "Java: end", e.output)


def cpp():
    f = tmp / "src" / "robot.cpp"
    f.write_text("""#include <iostream>
#include <string>
#include <vector>
struct Part { int id; std::string name; };
int add(int a, int b) {
    int c = a + b;
    return c;
}
int main() {
    std::vector<int> v{1, 2, 3};
    Part p{7, "arm"};
    int sum = 0;
    for (int i = 0; i < 5; i++) {
        sum = add(sum, i);
    }
    std::cout << "sum " << sum << p.id << v.size() << std::endl;
    return 4;
}
""")
    e = Editor()
    b = e.debug(f, {f: [{"line": 14, "condition": "i == 2"}]}, filters=())
    check(e.stopped() == ("breakpoint", 14, "main"), "C++: a condition", (b, e.reason, e.frames, e.output))
    check(e.frames[0]["source"]["path"] == str(f), "C++: source", e.frames[0])
    check(e.value("p.id * 2") == "14" and "arm" in str(e.variables()["p"]) + str(e.value("p.name")), "C++: variables", e.variables())
    e.go("stepIn")
    check(e.stopped()[2] == "add", "C++: step into", e.frames)
    e.go("next")
    e.stopped()
    e.go("stepOut")
    check(e.stopped()[2] == "main", "C++: step out", e.frames)
    e.ask("setBreakpoints", source={"path": str(f)}, breakpoints=[])
    e.go()
    check(e.end() == 4 and "sum 1073" in e.output, "C++: end", e.output)
    f.write_text("int main() {\n    volatile int* p = nullptr;\n    return *p;\n}\n")
    e = Editor()
    e.debug(f, {}, filters=())
    check(e.stopped()[1:] == (3, "main"), "C++: a crash", (e.reason, e.frames, e.output))
    e.go()
    check(e.end() == 139, "C++: the end after a crash", e.output)


def gone():
    """The brick is switched off while the program stands at a breakpoint. Must be the last one."""
    f = tmp / "src" / "gone.py"
    f.write_text("a = 1\nprint(a)\n")
    e = Editor()
    e.debug(f, {f: [{"line": 2}]})
    check(e.stopped()[1] == 2, "gone: a breakpoint", e.output)
    server.kill()
    start = time.monotonic()
    code = e.wait("exited")["exitCode"]
    e.wait("terminated")
    e.ask("continue", threadId=e.thread)
    e.ask("disconnect")
    e.process.wait(10)
    check(code == 1 and "not connected any more" in e.output and "Traceback" not in e.output and "Error" not in e.output,
          f"gone: the debugger ends with one message ({time.monotonic() - start:.0f} s)", e.output)


for what in sys.argv[3:] or ["python", "java", "gone"]:
    globals()[what]()
print(f"RESULT {fails} failures")
sys.exit(bool(fails))
