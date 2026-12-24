"""Compiles the examples from the guides in docs/.

usage: examples.py <bricked.jar>

In Python also the names from ev3core are checked, the other compilers do it themselves.
"""
import ast
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
INCLUDE = ROOT / "system/libev3core/include"
jar = Path(sys.argv[1]).resolve()
module = ast.parse((ROOT / "system/libev3core/bindings/python/ev3core.py").read_text())
classes = {n.name: n for n in module.body if isinstance(n, ast.ClassDef)}


def members(name):
    """All names in a class of ev3core and in the classes that it extends"""
    node, found = classes[name], set()
    for child in node.body:
        if isinstance(child, ast.FunctionDef):
            found.add(child.name)
        elif isinstance(child, ast.Assign):
            found |= {n.id for n in ast.walk(child.targets[0]) if isinstance(n, ast.Name)}
    return found.union(*(members(b.id) for b in node.bases if b.id in classes))


def check_python(code):
    variables = {}
    for node in ast.walk(ast.parse(code)):
        if isinstance(node, ast.Assign) and isinstance(node.value, ast.Call) and getattr(node.value.func, "id", "") in classes:
            variables[getattr(node.targets[0], "id", "")] = node.value.func.id
    errors = []
    for node in ast.walk(ast.parse(code)):
        if isinstance(node, ast.Attribute) and isinstance(node.value, ast.Name):
            owner = variables.get(node.value.id, node.value.id)
            if owner in classes and node.attr not in members(owner):
                errors.append(f"{owner}.{node.attr} does not exist")
    return "\n".join(errors)


def check(language, code, work):
    if language == "python":
        return check_python(code)
    if language == "java":
        name = re.search(r"public class (\w+)", code).group(1)
        command = ["javac", "--release", "8", "-Xlint:-options", "-cp", jar, "-d", work]
    else:
        name = "program"
        command = ["g++", "-std=c++20"] if language == "cpp" else ["gcc", "-std=c11"]
        command += ["-Wall", "-Wextra", "-Werror", "-fsyntax-only", "-I", INCLUDE]
    file = Path(work) / f"{name}.{language}"
    file.write_text(code)
    return subprocess.run([*command, file], capture_output=True, text=True).stderr


count = failures = 0
for guide in sorted((ROOT / "docs").glob("*.md")):
    for language, code in re.findall(r"^```(python|java|cpp|c)\n(.*?)^```", guide.read_text(), re.M | re.S):
        if language == "java" and "class " not in code:
            continue  # only a part of a program
        with tempfile.TemporaryDirectory() as work:
            error = check(language, code, work)
        count += 1
        if error:
            failures += 1
            print(f"FAIL  {guide.name}:\n{code}\n{error}")
print(f"{count} examples\nRESULT {failures} failures")
sys.exit(1 if failures else 0)
