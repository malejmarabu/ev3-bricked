#!/usr/bin/env python3
"""Checks that C++, Python and Java have the same API, see bindings/api.txt.

    api.py <bricked.jar>
"""
import re
import subprocess
import sys
import types
from pathlib import Path

core = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(core / "bindings/python"))
sys.path.insert(0, str(core / "bindings"))
sys.dont_write_bytecode = True
sys.modules["_ev3"] = types.ModuleType("_ev3")
import ev3core
from generate import camel, functions

# names that are not the same in C++
CPP = {"PairingRequest": "Request"}
failures = 0


def check(ok, language, name):
    global failures
    if not ok:
        print(f"FAIL  {name} is missing in {language}")
        failures += 1


headers = "\n".join(re.sub(r"//.*", "", p.read_text()) for p in (core / "include/ev3").glob("*.hpp"))


def cpp_class(name):
    """Text of the class and its base classes."""
    m = re.search(r"\b(?:class|struct|enum class) %s\b(?:\s*:\s*(?:public )?(\w+))?\s*\{" % name, headers)
    if not m:
        return ""
    depth, at = 1, m.end()
    while depth:
        depth += {"{": 1, "}": -1}.get(headers[at], 0)
        at += 1
    return headers[m.end():at] + (cpp_class(m[1]) if m[1] and m[1] != "uint8_t" else "")


jar = sys.argv[1]
spec = [l.split() for l in (core / "bindings/api.txt").read_text().splitlines() if l and l[0] != "#"]
java = {}
for block in subprocess.run(["javap", "-cp", jar, *["dev.bricked." + s[0] for s in spec]], capture_output=True,
                            text=True).stdout.split("Compiled from ")[1:]:
    head = re.search(r"(?:class|enum) dev\.bricked\.(\w+)(?: extends dev\.bricked\.(\w+))?", block)
    java[head[1]] = (block, head[2])


def java_has(name, member):
    block, base = java.get(name, ("", None))
    return bool(re.search(r"public .*\b%s[(;]" % re.escape(member), block)) or bool(base and java_has(base, member))


count = 0
for name, *members in spec:
    text = cpp_class(CPP.get(name, name))
    python = getattr(ev3core, name, None)
    for m in members:
        kind, m = (m[-1], m[:-1]) if m[-1] in "*=" else ("", m)
        full, count = f"{name}.{m}", count + 1
        in_cpp = m
        if kind == "=" and m.isupper() and name != "Port":
            in_cpp = m.capitalize()
        # a port, a value or a method
        check(re.search(r"\b%s\b" % in_cpp, text), "C++", full)
        # fields of Motor and Sensor are made by the constructor
        check(hasattr(python, m) or m == "port" or (m == "set_mode" and isinstance(python.mode, property)), "Python", full)
        in_java = {"wait": "await"}.get(m, camel(m) if kind != "*" else camel("get_" + m))
        check(java_has(name, in_java), "Java", full)

# everything in _ev3 that Python uses must exist
names = {f.name for f in functions((core / "include/ev3/c_api.h").read_text())}
for used in set(re.findall(r"_ev3\.(\w+)", (core / "bindings/python/ev3core.py").read_text())):
    check(used in names, "c_api.h", used)
print(f"{count} names in 3 languages")
print("RESULT", failures, "failures")
sys.exit(1 if failures else 0)
