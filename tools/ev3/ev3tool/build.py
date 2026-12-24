"""Turns a source file or a project into files for the brick."""

import ast
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import zipfile

from . import client, store
from .link import LinkError

PROJECT = "ev3.json"
DATA = "ev3-data"  # files that programs have made on the brick, they are not sent back
SKIP = {"__pycache__", "node_modules", "venv", "build", "out", "target", "typings", DATA, PROJECT}
CPP = {".cpp", ".cc", ".cxx", ".c"}
FLAGS = ["-march=armv5te", "-mtune=arm926ej-s", "-Wall", "-Wextra"]


def sdk():
    """The folder with the API of all languages"""
    base = client.archive()
    if not base.is_file():
        return base / "sdk"
    target = store.HOME / "sdk"
    stamp = hashlib.sha256(base.read_bytes()).hexdigest()
    try:
        if (target / "stamp").read_text() == stamp:
            return target
    except OSError:
        pass
    with zipfile.ZipFile(base) as z:
        for name in z.namelist():
            if name.startswith("sdk/") and not name.endswith("/"):
                to = store.HOME / name
                to.parent.mkdir(parents=True, exist_ok=True)
                to.write_bytes(z.read(name))
    (target / "stamp").write_text(stamp)
    return target


class Plan:
    """What to upload and what to start. The rest is for the debugger: kind is None when it cannot be debugged."""

    def __init__(self, files, main, folder="", kind=None, sources=(), main_class=None, symbols=None):
        self.files, self.main, self.folder = files, main, folder
        self.kind, self.sources, self.main_class, self.symbols = kind, list(sources), main_class, symbols


def project_of(path):
    """The folder with ev3.json that the path belongs to"""
    path = path.resolve()
    for folder in [path, *path.parents] if path.is_dir() else path.parents:
        if (folder / PROJECT).is_file():
            return folder
    return None


def settings_of(folder):
    try:
        settings = json.loads((folder / PROJECT).read_text(encoding="utf-8"))
    except ValueError as e:
        raise LinkError(f"{folder / PROJECT}: {e}") from e
    name = settings.setdefault("name", folder.name)
    if not re.fullmatch(r"[\w .-]+", name) or name.startswith("."):
        raise LinkError(f"{folder / PROJECT}: the name can have only letters, digits, spaces, dots and dashes")
    return settings


def files_of(folder):
    out = []
    for root, folders, names in os.walk(folder):
        folders[:] = sorted(f for f in folders if not f.startswith(".") and f not in SKIP)
        out += [pathlib.Path(root) / n for n in sorted(names) if not n.startswith(".") and n not in SKIP]
    return out


def cache(folder):
    # The project stays clean and the compiler can use a folder that is not in the cloud.
    target = store.HOME / "build" / hashlib.sha256(str(folder).encode()).hexdigest()[:16]
    target.mkdir(parents=True, exist_ok=True)
    return target


def _run(command, **options):
    try:
        done = subprocess.run([str(c) for c in command], stdout=sys.stderr, **options)
    except OSError as e:
        raise LinkError(f"{command[0]}: {e}") from e
    if done.returncode:
        raise LinkError("the program was not built")


# ---------------------------------------------------------------- Java


def jdk():
    """The folder bin of a JDK that can compile for Java 8"""
    exe = ".exe" if sys.platform == "win32" else ""
    places = [os.environ.get("EV3_JDK"), os.environ.get("JAVA_HOME")]
    on_path = shutil.which("javac")
    if on_path:
        places.append(pathlib.Path(on_path).resolve().parent.parent)
    for base in (pathlib.Path.home() / ".jdks", pathlib.Path(os.environ.get("ProgramFiles", "/none")) / "Java",
                 pathlib.Path(os.environ.get("ProgramFiles", "/none")) / "Eclipse Adoptium", pathlib.Path("/usr/lib/jvm")):
        if base.is_dir():
            places += sorted(base.iterdir())
    for place in filter(None, places):
        place = pathlib.Path(place)
        if (place / "bin" / f"javac{exe}").is_file() and (place / "lib" / "ct.sym").is_file() and (place / "release").is_file():
            version = re.search(r'JAVA_VERSION="(\d+)', (place / "release").read_text(errors="replace"))
            if version and 9 <= int(version[1]):
                return place / "bin"
    raise LinkError("no JDK 9 or newer was found. Install one or set EV3_JDK to its folder.")


def class_of(source):
    text = source.read_text(encoding="utf-8", errors="replace")
    package = re.search(r"^\s*package\s+([\w.]+)\s*;", text, re.M)
    return (package[1] + "." if package else "") + source.stem


def has_main(source):
    return re.search(r"\bstatic\s+(?:final\s+)?void\s+main\s*\(", source.read_text(encoding="utf-8", errors="replace"))


def java(folder, sources, main_class, name, libraries=(), resources=()):
    tools, target = jdk(), cache(folder)
    classes = target / "classes"
    shutil.rmtree(classes, ignore_errors=True)
    classes.mkdir()
    path = os.pathsep.join(str(p) for p in [sdk() / "java" / "bricked.jar", *libraries])
    listing = target / "sources.txt"
    listing.write_text("".join('"%s"\n' % str(s).replace("\\", "/") for s in sources), encoding="utf-8")
    _run([tools / "javac", "--release", "8", "-Xlint:-options", "-g", "-encoding", "UTF-8", "-cp", path, "-d", classes, f"@{listing}"])
    jar = target / f"{name}.jar"
    with zipfile.ZipFile(jar, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(zipfile.ZipInfo("META-INF/MANIFEST.MF"), f"Manifest-Version: 1.0\nMain-Class: {main_class}\n")
        added = {"META-INF/MANIFEST.MF"}
        for library in libraries:  # one file is easier to copy and to start from the menu
            with zipfile.ZipFile(library) as l:
                for entry in l.namelist():
                    if not entry.endswith("/") and entry not in added and not re.match(r"META-INF/.*\.(SF|RSA|DSA)$|module-info", entry):
                        added.add(entry)
                        z.writestr(zipfile.ZipInfo(entry), l.read(entry), zipfile.ZIP_DEFLATED)
        for base, files in ((classes, files_of(classes)), *resources):
            for f in files:
                entry = f.relative_to(base).as_posix()
                if entry not in added:
                    added.add(entry)
                    # the same program is always the same file, so it is not sent again
                    z.writestr(zipfile.ZipInfo(entry), f.read_bytes(), zipfile.ZIP_DEFLATED)
    return jar


# ---------------------------------------------------------------- C and C++


def compiler():
    name = os.environ.get("EV3_CXX", "arm-linux-gnueabi-g++")
    try:
        return find_tool(name)
    except LinkError:
        raise LinkError(f"{name} was not found. Install the package g++-arm-linux-gnueabi, in Windows into WSL.") from None


def find_tool(name):
    """The command of a program for developers, in Windows also from WSL, and a function for its paths"""
    if shutil.which(name):
        return [name], str
    if sys.platform == "win32" and shutil.which("wsl"):
        for distribution in _distributions():
            prefix = ["wsl", *distribution, "-e"]
            if subprocess.run([*prefix, "which", name], capture_output=True).returncode == 0:

                def convert(path):
                    path = str(path)
                    share = re.match(r"\\\\wsl(?:\.localhost|\$)\\[^\\]+(\\.*)", path)
                    if share:
                        return share[1].replace("\\", "/")
                    return subprocess.run([*prefix, "wslpath", "-a", path.replace("\\", "/")], capture_output=True, text=True).stdout.strip()

                return [*prefix, name], convert
    raise LinkError(f"{name} was not found")


def _distributions():
    yield []
    try:
        text = subprocess.run(["wsl", "-l", "-q"], capture_output=True).stdout.decode("utf-16-le", "replace")
    except OSError:
        return
    for name in text.replace("\0", "").split():
        yield ["-d", name]


def cpp(folder, sources, name, debug=False):
    command, convert = compiler()
    target = cache(folder) / (f"{name}.debug" if debug else name)
    base = sdk()
    c_only = all(s.suffix == ".c" for s in sources)
    language = ["-x", "c", "-std=gnu17"] if c_only else ["-std=c++20"]
    includes = {f for f in (folder, folder / "include") if f.is_dir()}
    print(f"compiling {name}", file=sys.stderr)
    # The addresses in messages of the compiler shall be the ones that the editor knows.
    _run([*command, *language, *FLAGS, *(["-O0", "-g"] if debug else ["-O2", "-s"]), "-I", convert(base / "include"), *(a for f in includes for a in ("-I", convert(f))),
          *map(convert, sources), "-x", "none", "-L", convert(base / "lib"), "-lev3core", "-lpthread", "-static-libstdc++", "-static-libgcc",
          "-o", convert(target)])
    if not debug:
        return target, None
    # the brick gets it without the names, it is much smaller
    small = target.with_name(name)
    strip, _ = find_tool(command[-1].replace("g++", "strip"))
    _run([*strip, "-o", convert(small), convert(target)])
    return small, target


# ---------------------------------------------------------------- all


def companions(main):
    """Modules and data next to a script that it uses, found in its text. They have to be on the brick too."""
    base = main.parent
    library = {p.stem for p in (sdk() / "python").glob("*.py")} | {main.stem}
    found, todo = [], [main]

    def add(path):
        if path.is_file() and path != main and path not in found:
            found.append(path)
            if path.suffix == ".py":
                todo.append(path)

    def module(folder, parts):
        if not parts or (folder == base and parts[0] in library):
            return
        for i, part in enumerate(parts):
            add(folder / f"{part}.py")
            folder = folder / part
            if not folder.is_dir():
                return
            # a package can load its parts in any way
            if (folder / "__init__.py").is_file():
                for f in files_of(folder):
                    add(f)
                return

    while todo:
        path = todo.pop()
        try:
            tree = ast.parse(path.read_bytes())
        except (SyntaxError, ValueError):
            continue  # Python says it better
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for name in node.names:
                    module(base, name.name.split("."))
            elif isinstance(node, ast.ImportFrom):
                folder = path.parent if node.level else base
                for _ in range(node.level - 1):
                    folder = folder.parent
                if folder != base and base not in folder.parents:
                    continue
                parts = node.module.split(".") if node.module else []
                module(folder, parts)
                for name in node.names:
                    module(folder, [*parts, name.name])
            elif isinstance(node, ast.Constant) and isinstance(node.value, str) and 0 < len(node.value) < 200 and "\n" not in node.value:
                name = pathlib.PurePosixPath(node.value.replace("\\", "/"))
                if name.is_absolute() or ".." in name.parts or ":" in node.value or not name.suffix:
                    continue
                try:
                    if (base / name).stat().st_size <= 8 << 20:
                        add(base / name)
                except (OSError, ValueError):
                    pass
    return found


def script_kind(path):
    """Only the big Python has a debugger."""
    with open(path, "rb") as f:
        return "python" if path.suffix == ".py" and b"micropython" not in f.readline() else None


def prepare(path, debug=False):
    """A Plan for a file or a project"""
    path = pathlib.Path(path).absolute()
    if not path.exists():
        raise LinkError(f"{path} does not exist")
    folder = project_of(path)
    if folder:
        settings = settings_of(folder)
        name = settings["name"]
        main = path if path.is_file() and path.name != PROJECT else None
        files = files_of(folder)
        # Another file of the project is started on its own.
        kind = main.suffix if main else pathlib.PurePath(settings.get("main", "")).suffix
        if not kind or kind == ".java":
            sources = [f for f in files if f.suffix == ".java"]
            if sources and (not main or main.suffix == ".java"):
                wanted = class_of(main) if main and has_main(main) else settings.get("main", "").removesuffix(".java").replace("/", ".")
                if not wanted:
                    wanted = next((class_of(s) for s in sources if has_main(s)), None)
                elif not main and "." not in wanted:  # a short name
                    wanted = next((class_of(s) for s in sources if s.stem == wanted), wanted)
                if not wanted:
                    raise LinkError("no class has a method main")
                libraries = [f for f in files if f.suffix == ".jar" and f.parent.name == "lib" and f.name != "bricked.jar"]
                extra = folder / "resources"
                resources = [(extra, files_of(extra))] if extra.is_dir() else []
                jar = java(folder, sources, wanted, name, libraries, resources)
                return Plan([(jar, jar.name, False)], jar.name, kind="java", sources=sources, main_class=wanted)
        if not kind or kind in CPP:
            sources = [f for f in files if f.suffix in CPP]
            if sources:
                program, symbols = cpp(folder, sources, name, debug)
                return Plan([(program, name, True)], name, kind="cpp", sources=sources, symbols=symbols)
        main = main or folder / settings.get("main", "main.py")
        if not main.is_file():
            raise LinkError(f"{main} does not exist, see \"main\" in {folder / PROJECT}")
        size = sum(f.stat().st_size for f in files)
        if size > 64 << 20:
            raise LinkError(f"{folder} has {size >> 20} MB, that is too much for the brick")
        return Plan([(f, f"{name}/{f.relative_to(folder).as_posix()}", f.suffix in (".sh", ".py")) for f in files],
                    f"{name}/{main.relative_to(folder).as_posix()}", name, script_kind(main))
    if path.is_dir():
        raise LinkError(f"{path} has no {PROJECT}, create a project with: ev3 new")
    if path.suffix == ".java":
        if not has_main(path):
            raise LinkError(f"{path.name} has no method main")
        # other classes next to it are found by the compiler
        jar = java(path, [path], class_of(path), path.stem)
        return Plan([(jar, jar.name, False)], jar.name, kind="java", sources=[path], main_class=class_of(path))
    if path.suffix in CPP:
        program, symbols = cpp(path.parent, [path], path.stem, debug)
        return Plan([(program, program.name, True)], program.name, kind="cpp", sources=[path], symbols=symbols)
    if path.suffix == ".py" and (more := companions(path)):  # in a folder, two programs may have modules of the same name
        return Plan([(f, f"{path.stem}/{f.relative_to(path.parent).as_posix()}", f.suffix in (".sh", ".py")) for f in [path, *more]],
                    f"{path.stem}/{path.name}", path.stem, script_kind(path))
    program = path.suffix in (".py", ".sh") or path.read_bytes()[:4] == b"\x7fELF"
    return Plan([(path, path.name, program)], path.name, kind=script_kind(path))
