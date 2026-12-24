"""What this computer remembers: its own number and the bricks that it knows."""

import json
import os
import pathlib
import platform
import secrets
import threading

HOME = pathlib.Path(os.environ.get("EV3_HOME") or pathlib.Path.home() / ".ev3")
_lock = threading.RLock()


def write(name, value):
    HOME.mkdir(parents=True, exist_ok=True)
    part = HOME / f"{name}.{os.getpid()}.new"
    with open(os.open(part, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w", encoding="utf-8") as f:
        json.dump(value, f, indent=1)
    os.replace(part, HOME / name)


def read(name, default):
    try:
        return json.loads((HOME / name).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return default


def computer():
    """The number and the name that a brick knows this computer by."""
    with _lock:
        me = read("computer.json", {})
        if len(me.get("id", "")) != 32:
            me = {"id": secrets.token_hex(16)}
            write("computer.json", me)
        return me["id"], platform.node() or "computer"


def bricks():
    """Known bricks by serial number: name, key, address, bluetooth"""
    with _lock:
        return read("bricks.json", {})


def remember(serial, **values):
    with _lock:
        known = bricks()
        entry = known.setdefault(serial, {})
        changed = {k: v for k, v in values.items() if v and entry.get(k) != v}
        if changed:
            entry.update(changed)
            write("bricks.json", known)


def forget(serial):
    with _lock:
        known = bricks()
        known.pop(serial, None)
        write("bricks.json", known)
