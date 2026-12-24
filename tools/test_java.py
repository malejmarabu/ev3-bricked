"""Tests which Java runtimes the tool accepts and that an update does not delete the one on the brick."""
import hashlib
import io
import pathlib
import struct
import sys
import tarfile
import tempfile
import zipfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent / "ev3"))
from ev3tool import java, update  # noqa: E402
from ev3tool.link import LinkError  # noqa: E402

fails = 0


def check(ok, text):
    global fails
    print(("ok    " if ok else "FAIL  ") + text)
    fails += not ok


def runtime(folder, machine=40, flags=0x5000200):
    for name in ("bin/java", "lib/rt.jar", "lib/arm/client/libjvm.so", "lib/arm/client/classes.jsa"):
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(b"x")
    (folder / "bin/java").write_bytes(b"\x7fELF\1\1" + bytes(12) + struct.pack("<H", machine) + bytes(16) + struct.pack("<I", flags) + bytes(12))


def refused(path, text):
    try:
        java.pack(path)
    except LinkError as e:
        return text in str(e)
    return False


with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t)
    runtime(t / "good" / "ejre")
    data = java.pack(t / "good" / "ejre")
    with tarfile.open(fileobj=io.BytesIO(data)) as z:
        names = {i.name: i for i in z.getmembers()}
    check("./bin/java" in names and names["./bin/java"].mode == 0o755 and names["./lib/rt.jar"].mode == 0o644, "a runtime is packed with the right modes")
    check(not any(n.endswith("classes.jsa") for n in names), "without the archive of classes of another brick")
    (t / "a.tar.gz").write_bytes(data)
    check(len(java.pack(t / "a.tar.gz")) > 0, "an archive works too")
    check(len(java.pack(t / "good")) > 0, "the folder above works too")
    runtime(t / "hard", flags=0x5000400)
    check(refused(t / "hard", "hard float"), "hard float is refused")
    runtime(t / "pc", machine=62)
    check(refused(t / "pc", "not a program for Linux on ARM"), "Java of a PC is refused")
    # a JDK of a desktop computer like the one from Azul
    jdk = t / "zulu" / "jdk"
    runtime(jdk / "jre")
    (jdk / "jre" / "lib" / "arm").rename(jdk / "jre" / "lib" / "aarch32")
    (jdk / "jre" / "lib" / "ext").mkdir()
    for name in ("LICENSE", "src.zip", "jre/lib/ext/nashorn.jar", "jre/lib/ext/sunec.jar", "jre/lib/aarch32/libawt.so", "jre/lib/aarch32/libjdwp.so"):
        (jdk / name).write_bytes(b"x")
    with zipfile.ZipFile(jdk / "jre/lib/rt.jar", "w") as z:
        for name in ("java/lang/String.class", "java/awt/Frame.class", "javax/swing/JFrame.class", "java/beans/PropertyChangeSupport.class"):
            z.writestr(name, "x")
    with tarfile.open(t / "jdk.tar.gz", "w:gz") as z:
        z.add(jdk, arcname="jdk")
    for what in (t / "zulu", t / "jdk.tar.gz"):
        with tarfile.open(fileobj=io.BytesIO(java.pack(what))) as z:
            names = {n.removeprefix("./") for n in z.getnames()}
            classes = set(zipfile.ZipFile(io.BytesIO(z.extractfile("./lib/rt.jar").read())).namelist())
        check({"bin/java", "LICENSE", "lib/ext/sunec.jar", "lib/aarch32/client/libjvm.so", "lib/aarch32/libjdwp.so"} <= names
              and not {"src.zip", "lib/ext/nashorn.jar", "lib/aarch32/libawt.so"} & names, f"{what.name}: only the files that a brick needs")
        check(classes == {"java/lang/String.class", "java/beans/PropertyChangeSupport.class"}, f"{what.name}: no classes for windows")

    # the download: only the right file is taken, and only once
    asked, data = [], (t / "jdk.tar.gz").read_bytes()
    java.store.HOME, java.SHA256, java.SIZE = t / "home", hashlib.sha256(data).hexdigest(), len(data)

    def web(content):
        def get(url):
            asked.append(url)
            return io.BytesIO(content)
        return get

    update._open = web(data[:-1])
    try:
        java.download(lambda *a: None)
        check(False, "a damaged download is refused")
    except LinkError as e:
        check("damaged" in str(e) and not list((t / "home/java").iterdir()), "a damaged download is refused")
    update._open = web(data)
    got = [java.download(lambda *a: None) for _ in range(2)]
    check(got[0].read_bytes() == data and got[0] == got[1] and len(asked) == 2 and asked[0].startswith("https://"), "the right one is kept for the next brick")

    (t / "ejdk" / "bin").mkdir(parents=True)
    (t / "ejdk" / "bin" / "jrecreate.sh").write_text("")
    check(refused(t / "ejdk", "jrecreate --profile"), "the package of Oracle itself is explained")
    check(refused(t / "none", "does not exist"), "a missing folder")

old = update.parse("F 755 aa 1 home/root/bricked/ejre1.8/bin/java\nL ejre1.8\thome/root/bricked/jre\nF 644 bb 1 usr/bin/old\n")
plan, _ = update.make_plan(old, update.parse("F 644 cc 1 usr/bin/new\n"), set(), {})
check(plan == ["F 644 cc 1 usr/bin/new", "X usr/bin/old"], "an update without Java leaves the one of the brick")
plan, _ = update.make_plan(old, update.parse("F 755 dd 1 home/root/bricked/ejre2/bin/java\nL ejre2\thome/root/bricked/jre\n"), set(), {})
check("X home/root/bricked/ejre1.8/bin/java" in plan, "an update with Java replaces it")
print(f"RESULT {fails} failures")
sys.exit(bool(fails))
