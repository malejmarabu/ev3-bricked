"""Installs the Java runtime on the brick, releases of the system are without it.

Azul builds OpenJDK 8 for the processor of the brick (ARM926EJ-S, one core, no floating point unit).
It is free (GPL-2.0 with the Classpath exception) and everybody may download it without an account.
The package is for desktop computers, so the parts that a brick cannot use are left out."""

import hashlib
import io
import pathlib
import struct
import tarfile
import tempfile
import zipfile

from . import client, store
from .link import LinkError

REMOTE = "/home/root/bricked/java.tar.gz"
SCRIPT = "/usr/lib/ev3/java.sh"

# This version is tested on the system of the brick. Azul keeps old ones.
NAME = "zulu8.98.0.201-ca-jdk8.0.514-linux_aarch32sf.tar.gz"
URL = f"https://cdn.azul.com/zulu/bin/{NAME}"
SHA256 = "d43711b932441faf92e8fe3eb19bba95b4de9f855127c894b5a39261f9a776a5"
SIZE = 114945681
SPACE = 80 << 20  # on the brick while it is installed

HELP = f"""Java for the brick is installed with: ev3 java
Without the internet: download {URL}
on another computer and run: ev3 java {NAME}"""

# ---------------------------------------------------------------- download


def _good(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while part := f.read(1 << 20):
            h.update(part)
    return h.hexdigest() == SHA256


def download(progress):
    """The package from Azul. It stays on the computer for other bricks."""
    from .update import _open  # with HTTPS, which is slow to load

    target = store.HOME / "java" / NAME
    if target.is_file() and _good(target):
        return target
    target.parent.mkdir(parents=True, exist_ok=True)
    part = target.with_name(NAME + ".part")
    try:
        with _open(URL) as r, open(part, "wb") as f:
            done = 0
            while data := r.read(1 << 16):
                f.write(data)
                done += len(data)
                progress("downloading", min(done, SIZE), SIZE)
    except OSError as e:
        part.unlink(missing_ok=True)
        raise LinkError(f"Java was not downloaded: {e}\n{HELP}") from e
    if not _good(part):
        part.unlink()
        raise LinkError(f"the downloaded Java is damaged, try it again.\n{HELP}")
    for old in target.parent.glob("*.tar.gz"):
        old.unlink()
    part.replace(target)
    return target


# ---------------------------------------------------------------- only what a brick needs

FILES = {
    "bin": "java keytool",
    "lib": "calendars.properties classlist content-types.properties currency.data hijrah-config-umalqura.properties jce.jar jsse.jar "
           "logging.properties net.properties resources.jar rt.jar tzdb.dat",
    "lib/ext": "sunec.jar sunjce_provider.jar zipfs.jar",
}
LIBRARIES = "jvm.cfg libdt_socket.so libinstrument.so libjava.so libjdwp.so libjsig.so libmanagement.so libnet.so libnio.so libnpt.so libsunec.so libverify.so libzip.so"
FOLDERS = ("client", "jli", "security", "management")

# windows, printing, sound of a computer, CORBA and web services
DESKTOP = tuple(f"{p}/" for p in """
    com/oracle com/sun/accessibility com/sun/activation com/sun/awt com/sun/corba com/sun/imageio com/sun/istack com/sun/java com/sun/media
    com/sun/org/glassfish com/sun/org/omg com/sun/rowset com/sun/swing com/sun/xml/internal/bind com/sun/xml/internal/fastinfoset
    com/sun/xml/internal/messaging com/sun/xml/internal/org com/sun/xml/internal/stream/buffer com/sun/xml/internal/txw2 com/sun/xml/internal/ws
    java/applet java/awt javax/accessibility javax/activation javax/activity javax/imageio javax/jws javax/print javax/rmi/CORBA javax/smartcardio
    javax/sound javax/swing javax/xml/bind javax/xml/soap javax/xml/ws org/omg sun/applet sun/audio sun/awt sun/corba sun/font sun/java2d sun/net/www/content/audio sun/print
    sun/security/smartcardio sun/security/tools/policytool sun/swing""".split())


def _slim(folder, target):
    """Copies the runtime of a desktop computer without what a brick cannot use."""
    lib = next(folder.glob("lib/*/client/libjvm.so")).parent.parent
    wanted = [folder / where / name for where, names in FILES.items() for name in names.split()]
    wanted += [lib / name for name in LIBRARIES.split()]
    for name in FOLDERS:
        wanted += [p for p in ((lib if name in ("client", "jli") else folder / "lib") / name).rglob("*") if p.is_file()]
    wanted += [p for p in [*folder.iterdir(), *folder.parent.iterdir()]
               if p.is_file() and p.name in ("LICENSE", "ASSEMBLY_EXCEPTION", "THIRD_PARTY_README", "release")]
    for path in wanted:
        if not path.is_file():
            continue
        to = target / (path.relative_to(folder) if folder in path.parents else path.name)
        to.parent.mkdir(parents=True, exist_ok=True)
        if path.name not in ("rt.jar", "resources.jar"):
            to.write_bytes(path.read_bytes())
            continue
        with zipfile.ZipFile(path) as old, zipfile.ZipFile(to, "w", zipfile.ZIP_DEFLATED) as new:
            for entry in old.infolist():
                if not entry.is_dir() and not entry.filename.startswith(DESKTOP):
                    new.writestr(entry, old.read(entry), zipfile.ZIP_DEFLATED)
    return target


# ---------------------------------------------------------------- installation


def _check(folder):
    java = folder / "bin" / "java"
    if not java.is_file():
        found = [p.parent.parent for p in folder.glob("**/bin/java") if (p.parent.parent / "lib" / "rt.jar").is_file()]
        if len(found) != 1:
            if list(folder.glob("**/bin/jrecreate*")):
                raise LinkError(f"{folder} is the package of Oracle for making a runtime, not the runtime itself. First run in it: "
                                f"bin/jrecreate --profile compact2 --vm client --dest ejre\n{HELP}")
            raise LinkError(f"there is no Java runtime in {folder}.\n{HELP}")
        folder, java = found[0], found[0] / "bin" / "java"
    head = java.read_bytes()[:52]
    if len(head) < 52 or head[:6] != b"\x7fELF\x01\x01" or struct.unpack("<H", head[18:20])[0] != 40:
        raise LinkError(f"{java} is not a program for Linux on ARM.\n{HELP}")
    if struct.unpack("<I", head[36:40])[0] & 0x400:
        raise LinkError(f"{java} is for processors with a floating point unit (hard float), the brick has none.\n{HELP}")
    if not list(folder.glob("lib/*/client/libjvm.so")):
        raise LinkError(f"{folder} has no client VM, the only one that fits into the memory of the brick.\n{HELP}")
    return folder


def pack(path):
    """The runtime from a folder or an archive as a .tar.gz"""
    path = pathlib.Path(path)
    if path.is_file():
        with tempfile.TemporaryDirectory() as tmp:
            try:
                if zipfile.is_zipfile(path):
                    with zipfile.ZipFile(path) as z:
                        z.extractall(tmp)
                else:
                    with tarfile.open(path) as t:
                        members = t.getmembers()
                        if any(m.name.endswith("/jre/lib/rt.jar") for m in members):  # a JDK, its tools are not needed
                            members = [m for m in members if "/jre/" in m.name or m.name.count("/") == 1]
                        t.extractall(tmp, members, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
            except (tarfile.TarError, zipfile.BadZipFile, OSError) as e:
                raise LinkError(f"{path}: {e}") from e
            return pack(tmp)
    if not path.is_dir():
        raise LinkError(f"{path} does not exist.\n{HELP}")
    folder = _check(path)
    if (folder / "lib" / "ext" / "nashorn.jar").is_file():  # not a runtime for small devices
        with tempfile.TemporaryDirectory() as tmp:
            return _pack(_slim(folder, pathlib.Path(tmp)))
    return _pack(folder)


def _pack(folder):
    out = io.BytesIO()

    def entry(info):
        if info.name.endswith("classes.jsa"):  # it is valid only for the brick where it was made
            return None
        info.uid = info.gid = 0
        info.uname = info.gname = "root"
        info.mode = 0o755 if info.isdir() or info.name.startswith("./bin/") or info.name.endswith(".so") else 0o644
        return info

    with tarfile.open(fileobj=out, mode="w:gz", compresslevel=6, format=tarfile.USTAR_FORMAT) as t:
        t.add(folder, arcname=".", filter=entry)
    return out.getvalue()


def install(path, brick, wait, progress, force=False):
    """Returns the version of Java and if it was there already. Without a path Java is downloaded, but only for a brick that has none."""
    from .update import Brick

    b = Brick(brick, wait)  # nobody wants to download it and then find out that there is no brick
    free = b.info()["free"]
    if not path and not force:
        code, text = b.shell("/home/root/bricked/jre/bin/java -version 2>&1")
        if code == 0 and "version" in text:
            return text.splitlines()[0].strip(), True
    if free < SPACE:
        raise LinkError(f"Java needs {SPACE >> 20} MB on the card, only {free >> 20} MB are free")
    path = path or download(progress)
    progress("preparing", 0, 1)
    data = pack(path)
    r = client.Request("put", REMOTE, "-", brick=b.brick, wait=wait)
    for i in range(0, len(data), 16384):
        r.send(data[i : i + 16384])
        progress("uploading", min(i + 16384, len(data)), len(data))
    r.end()
    r.read()
    progress("installing", 1, 1)
    r = client.Request("exec", f"{SCRIPT} install {REMOTE} 2>&1", brick=r.brick, wait=wait)
    text = r.read().decode("utf-8", "replace").strip()
    if r.result != "0":
        raise LinkError(text or "Java was not installed")
    return text, False
