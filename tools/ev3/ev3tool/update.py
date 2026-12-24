"""Updates of the system on the brick, from a file or from the releases of a project on GitHub."""

import gzip
import hashlib
import json
import re
import time
import urllib.error
import urllib.request
import zipfile

from . import PROJECT, client, store
from .link import LinkError

MANIFEST = "/usr/lib/ev3/manifest"
SCRIPT = "/usr/lib/ev3/update.sh"
ENDING = ".ev3update"
RESERVE = 8 << 20  # stays free on the card
JAVA = re.compile(r"home/root/bricked/(jre$|ejre[^/]*(/|$))")


def number(version):
    return tuple(int(n) for n in re.findall(r"\d+", version.partition("-")[0])[:4])


# ---------------------------------------------------------------- releases


def source():
    return store.read("settings.json", {}).get("updates") or PROJECT


def set_source(text):
    text = re.sub(r"^https?://github\.com/", "", text.strip()).removesuffix(".git").strip("/")
    if text and not re.fullmatch(r"[\w.-]+/[\w.-]+", text):
        raise LinkError("the source of updates is a project on GitHub: owner/name")
    settings = store.read("settings.json", {})
    settings["updates"] = text
    store.write("settings.json", settings)


def _open(url):
    request = urllib.request.Request(url, headers={"User-Agent": "ev3-tool", "Accept": "application/vnd.github+json, application/octet-stream"})
    try:
        return urllib.request.urlopen(request, timeout=20)
    except urllib.error.HTTPError as e:
        raise LinkError(f"{url}: {e.code} {e.reason}") from e
    except OSError as e:
        raise LinkError(f"{url}: {e}") from e


def latest():
    """The newest release or None"""
    project = source()
    if not project:
        return None
    try:
        with _open(f"https://api.github.com/repos/{project}/releases/latest") as r:
            release = json.load(r)
    except LinkError as e:
        if "404" in str(e):
            return None
        raise
    for asset in release.get("assets", []):
        if asset["name"].endswith(ENDING):
            digest = asset.get("digest") or ""
            return {"version": release["tag_name"].lstrip("vV"), "notes": release.get("body") or "", "page": release["html_url"], "size": asset["size"],
                    "url": asset["browser_download_url"], "sha256": digest.removeprefix("sha256:") if digest.startswith("sha256:") else ""}
    return None


def download(release, progress):
    if not release["url"].startswith("https://"):
        raise LinkError("the update is not on a safe address")
    folder = store.HOME / "updates"
    folder.mkdir(parents=True, exist_ok=True)
    target = folder / (re.sub(r"[^\w.-]", "_", release["version"]) + ENDING)

    def good(path):
        if not release["sha256"]:
            return zipfile.is_zipfile(path)
        with open(path, "rb") as f:
            h = hashlib.sha256()
            while part := f.read(1 << 20):
                h.update(part)
        return h.hexdigest() == release["sha256"]

    if target.is_file() and good(target):
        return target
    part = target.with_suffix(".part")
    with _open(release["url"]) as r, open(part, "wb") as f:
        done = 0
        while data := r.read(1 << 16):
            f.write(data)
            done += len(data)
            progress("downloading", done, release["size"])
    if not good(part):
        part.unlink()
        raise LinkError("the downloaded update is damaged, try it again")
    for old in folder.glob(f"*{ENDING}"):
        old.unlink()
    part.replace(target)
    return target


# ---------------------------------------------------------------- the brick


class Brick:
    def __init__(self, brick, wait):
        self.brick, self.wait = brick, wait

    def ask(self, *words):
        return client.Request(*words, brick=self.brick, wait=self.wait).read()

    def shell(self, command):
        r = client.Request("exec", command, brick=self.brick, wait=self.wait)
        text = r.read().decode("utf-8", "replace")
        return int(r.result or 0), text

    def info(self):
        info = json.loads(self.ask("info"))
        self.brick = self.brick or info["serial"]  # the rest goes to the same one
        return info


def parse(text):
    """path -> (kind, mode, sha256 or target, time)"""
    out = {}
    for line in text.splitlines():
        kind, _, rest = line.partition(" ")
        if kind == "F":
            mode, digest, when, path = rest.split(" ", 3)
            out[path] = kind, mode, digest, when
        elif kind == "L":
            target, path = rest.split("\t")
            out[path] = kind, "", target, ""
        elif kind == "D":
            mode, path = rest.split(" ", 1)
            out[path] = kind, mode, "", ""
        else:
            raise LinkError("the list of files is damaged")
    return out


def make_plan(old, new, changed, boot):
    """The lines for PID 1 and the files that it needs. changed: files in /etc that the user has changed"""
    plan, last = [], {}
    for path, (kind, mode, data, when) in new.items():
        before = old.get(path)
        if path in changed and before:
            continue
        if kind == "D":
            if before != (kind, mode, data, when):
                plan.append(f"D {mode} {path}")
        elif kind == "L":
            if not before or before[0] != "L" or before[2] != data:
                plan.append(f"L {data}\t{path}")
        # The archive of Java classes is valid only for the times of the jars.
        elif not before or before[:3] != (kind, mode, data) or (path.endswith(".jar") and before[3] != when):
            last[data] = len(plan)
            plan.append(f"F {mode} {data} {when} {path}")
    for data, i in last.items():
        for j, line in enumerate(plan):
            if j != i and line.startswith("F ") and line.split(" ")[2] == data:
                plan[j] = "C" + line[1:]  # it is needed once more
    # Releases are without Java, the one that is on the brick stays.
    java = any(JAVA.match(path) for path in new)
    for path, (kind, *_) in old.items():
        if not java and JAVA.match(path):
            continue
        if path not in new and kind != "D" and path not in changed:
            plan.append(f"X {path}")
    needed = list(last)
    for name, digest in boot.items():
        plan.insert(0, f"B {digest} {name}")
        if digest not in needed:
            needed.append(digest)
    return plan, needed


def check(args_brick, wait):
    info = Brick(args_brick, wait).info()
    release = latest()
    installed = info.get("os") or ""
    return {"brick": info["name"], "serial": info["serial"], "installed": installed, "source": source(), "release": release,
            "available": bool(release and number(release["version"]) > number(installed or "0"))}


def install(path, brick, wait, progress, force=False):
    """Returns the version, the brick and whether to call prepare_java(). Before that the brick must be restarted."""
    b = Brick(brick, wait)
    info = b.info()
    try:
        z = zipfile.ZipFile(path)
        about = json.loads(z.read("update.json"))
        text = z.read("manifest")
    except (OSError, KeyError, ValueError, zipfile.BadZipFile) as e:
        raise LinkError(f"{path} is not an update of Bricked OS") from e
    if about["format"] != 1:
        raise LinkError("this update needs a newer version of the tool ev3")
    if not info.get("os"):
        raise LinkError("this system is too old for updates. Write the image to the SD card once more, the next versions can be installed from here.")
    if not force and number(about["version"]) < number(info["os"]):
        raise LinkError(f"the brick has a newer version ({info['os']}), use --force to go back to {about['version']}")
    state = json.loads(first(b, "watch", 1000))
    if 0 < state["battery"]["mv"] and state["battery"]["percent"] < 20 and not force:
        raise LinkError(f"the battery has only {state['battery']['percent']} %, charge it first")
    old, new = parse(b.ask("get", MANIFEST).decode()), parse(text.decode())
    # The settings that the user has changed stay.
    settings = [p for p, v in old.items() if p.startswith("etc/") and v[0] == "F"]
    _, sums = b.shell("cd / && sha256sum " + " ".join(f"'{p}'" for p in settings if "'" not in p) + " 2>/dev/null")
    now = {line[66:]: line[:64] for line in sums.splitlines()}
    changed = {p for p in settings if now.get(p) != old[p][2]}
    changed |= {p for p in new if p.startswith("etc/") and p not in old and now.get(p)}
    boot = dict(about.get("boot", {}))
    _, sums = b.shell("cd /media/bootfs && sha256sum " + " ".join(f"'{n}'" for n in boot))
    for line in sums.splitlines():
        if boot.get(line[66:]) == line[:64]:
            del boot[line[66:]]
    plan, needed = make_plan(old, new, changed, boot)
    if not plan:
        raise LinkError(f"{about['version']} is already installed")
    # the list itself comes last, then the brick has everything
    digest = hashlib.sha256(text).hexdigest()
    plan.append(f"F 644 {digest} 0 {MANIFEST[1:]}")

    code, out = b.shell("[ ! -e /.update/state ] || { echo 'an update waits already, restart the brick'; exit 1; }; mkdir -p /.update/files")
    if code:
        raise LinkError(out.strip())
    # what was sent before the connection was lost
    there = {line.split("\t")[3].removesuffix(".gz") for line in b.ask("list", "/.update/files").decode().splitlines() if ".part" not in line}
    missing = [d for d in needed if d not in there]
    sizes = {d: z.getinfo(f"files/{d}").file_size for d in missing}
    if sum(sizes.values()) + RESERVE > info["free"]:
        raise LinkError(f"the update needs {(sum(sizes.values()) + RESERVE) >> 20} MB, only {info['free'] >> 20} MB are free")
    total, done = sum(z.getinfo(f"files/{d}").compress_size for d in missing) or 1, 0

    def send(name, data, report=True):
        nonlocal done
        r = client.Request("put", f"/.update/{name}", "-", brick=b.brick, wait=60)
        for i in range(0, len(data), 16384):
            r.send(data[i : i + 16384])
        r.end()
        r.read()
        if report:
            done += len(data)
            progress("uploading", min(done, total), total)

    for d in missing:
        data = z.read(f"files/{d}")
        if hashlib.sha256(data).hexdigest() != d:
            raise LinkError(f"{path} is damaged")
        send(f"files/{d}.gz", gzip.compress(data, 6, mtime=0))
    send(f"files/{digest}.gz", gzip.compress(text, 6, mtime=0), False)
    send("plan", ("\n".join(plan) + "\n").encode(), False)
    progress("checking", 1, 1)
    code, out = b.shell(f"{SCRIPT} check 2>&1")
    if code:
        raise LinkError(f"the update could not be prepared, try it again: {out.strip()}")
    java = not any(JAVA.match(p) for p in new) and any(line.endswith("/bricked.jar") for line in plan)
    return about["version"], b.brick, java


def prepare_java(brick):
    """The archive of Java classes belongs to the old API. Only when the brick has Java."""
    Brick(brick, 20).shell("/usr/lib/ev3/java.sh cache")


def first(b, *words):
    r = client.Request(*words, brick=b.brick, wait=b.wait)
    data = b""
    for part in r:
        data += part
        try:
            json.loads(data)
        except ValueError:
            continue
        r.cancel()
        return data
    raise LinkError("no answer")


def restart(brick, version, progress, limit=240):
    """Restarts the brick and waits until the new version works."""
    client.Request("power", "reboot", brick=brick).read()
    end = time.monotonic() + limit
    time.sleep(8)
    while time.monotonic() < end:
        progress("installing", 1, 1)
        try:
            b = Brick(brick, 10)
            info = b.info()
            code, failed = b.shell("cat /.update/failed")
            if code == 0:
                b.shell(f"{SCRIPT} cancel")
                raise LinkError(f"the update was not installed: {failed.strip()}")
            if info.get("os") == version:
                return True
        except LinkError as e:
            if "not installed" in str(e):
                raise
        time.sleep(2)
    return False
