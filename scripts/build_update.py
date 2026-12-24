#!/usr/bin/env python3
"""Update files of the system.

usage: build_update.py manifest <rootfs> <version>
           writes the version and the list of all files into the rootfs
       build_update.py pack <rootfs> <boot files...> <output.ev3update>
           makes the file that the tool ev3 installs over USB, Wi-Fi or Bluetooth

The list has one file on a line, the same format is in the plan of system/native/src/update.c:
    F <mode> <sha256> <time> <path>, L <target><tab><path>, D <mode> <path>
"""
import datetime
import hashlib
import json
import os
import pathlib
import stat
import sys
import zipfile

MANIFEST = "usr/lib/ev3/manifest"
RELEASE = "etc/bricked-release"
# made at the start or by the user
SKIP = {"dev", "proc", "sys", "tmp", "run", "var/run", "media", ".update", MANIFEST}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while part := f.read(1 << 20):
            h.update(part)
    return h.hexdigest()


def manifest(root, version):
    now = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d")
    (root / RELEASE).write_text(f"{version}\n{now}\n")
    lines = []

    def walk(folder):
        for entry in sorted(os.scandir(folder), key=lambda e: e.name):
            name = pathlib.Path(entry.path).relative_to(root).as_posix()
            if name in SKIP:
                continue
            if "\n" in name or "\t" in name:
                raise SystemExit(f"a wrong name of a file: {name!r}")
            info = entry.stat(follow_symlinks=False)
            mode = f"{stat.S_IMODE(info.st_mode):o}"
            if entry.is_symlink():
                lines.append(f"L {os.readlink(entry.path)}\t{name}")
            elif entry.is_dir():
                lines.append(f"D {mode} {name}")
                walk(entry.path)
            elif entry.is_file():
                lines.append(f"F {mode} {sha256(entry.path)} {int(info.st_mtime)} {name}")

    walk(root)
    target = root / MANIFEST
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("\n".join(lines) + "\n")
    print(f"[update] {version}: {len(lines)} files")


def pack(root, boot, out):
    version, date = (root / RELEASE).read_text().split("\n")[:2]
    text = (root / MANIFEST).read_text()
    done = set()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:

        def add(path, digest):
            if digest not in done:
                done.add(digest)
                z.write(path, f"files/{digest}")

        for line in text.splitlines():
            if line.startswith("F "):
                _, _, digest, _, name = line.split(" ", 4)
                if sha256(root / name) != digest:
                    raise SystemExit(f"{name} has changed after the list was made")
                add(root / name, digest)
        files = {}
        for path in boot:
            files[path.name] = sha256(path)
            add(path, files[path.name])
        z.writestr("manifest", text)
        z.writestr("update.json", json.dumps({"format": 1, "version": version, "date": date, "boot": files}, indent=1))
    print(f"[update] {out} ({out.stat().st_size / 1e6:.1f} MB)")


if __name__ == "__main__":
    what, *rest = sys.argv[1:] or [""]
    if what == "manifest" and len(rest) == 2:
        manifest(pathlib.Path(rest[0]), rest[1])
    elif what == "pack" and len(rest) >= 3:
        pack(pathlib.Path(rest[0]), [pathlib.Path(p) for p in rest[1:-1]], pathlib.Path(rest[-1]))
    else:
        raise SystemExit(__doc__)
