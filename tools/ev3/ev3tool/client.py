"""Talks to the process in the background, starts it when it does not run."""

import json
import os
import pathlib
import re
import secrets
import socket
import subprocess
import sys
import threading
import time
import zipfile

from . import __version__, store
from .daemon import frame, read_frame
from .link import LinkError


def archive():
    """The file or folder that Python runs to start this tool"""
    return pathlib.Path(__file__).resolve().parent.parent


def version():
    """Number and time of the build. Copies of one build in the editors and in the command line have the same."""
    try:
        if archive().is_file():
            with zipfile.ZipFile(archive()) as z:
                built = max(i.date_time for i in z.infolist())
        else:
            built = time.localtime(max(f.stat().st_mtime for f in archive().glob("ev3tool/*.py")))[:6]
        return f"{__version__}-{'%04d%02d%02d%02d%02d%02d' % tuple(built)}"
    except (OSError, ValueError, zipfile.BadZipFile):
        return __version__


def _order(v):
    return [int(n) for n in re.findall(r"\d+", str(v))]


def _spawn():
    command = [sys.executable, str(archive()) if archive().is_file() else "-m", *([] if archive().is_file() else ["ev3tool"]), "daemon"]
    store.HOME.mkdir(parents=True, exist_ok=True)
    options = {"stdin": subprocess.DEVNULL, "stdout": subprocess.DEVNULL, "cwd": str(store.HOME), "close_fds": True}
    if not archive().is_file():
        options["env"] = {**os.environ, "PYTHONPATH": str(archive())}
    with open(store.HOME / "daemon.log", "w") as log:
        options["stderr"] = log
        if sys.platform != "win32":
            subprocess.Popen(command, start_new_session=True, **options)
            return
        flags = subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP
        try:  # an editor ends everything in its job when it is closed
            subprocess.Popen(command, creationflags=flags | subprocess.CREATE_BREAKAWAY_FROM_JOB, **options)
        except OSError:
            subprocess.Popen(command, creationflags=flags, **options)


def _dial(**request):
    where = store.read("daemon.json", None)
    if not where:
        raise OSError("not running")
    sock = socket.create_connection(("127.0.0.1", where["port"]), 3)
    sock.settimeout(None)
    sock.sendall(json.dumps({**request, "token": where["token"]}).encode() + b"\n")
    return sock


def _line(sock):
    line = b""
    while not line.endswith(b"\n"):
        c = sock.recv(1)
        if not c:
            raise OSError("closed")
        line += c
    return json.loads(line)


_checked = False


def dial(**request):
    global _checked
    end = time.monotonic() + 40
    spawned = -100
    while not _checked:
        try:
            with _dial(op="version") as sock:
                # Only a newer build replaces the running process, or two editors would end it for each other.
                if _order(_line(sock)["version"]) >= _order(version()):
                    _checked = True
                    break
            with _dial(op="quit") as sock:
                _line(sock)
        except (OSError, ValueError):
            pass
        if time.monotonic() - spawned > 15:
            _spawn()
            spawned = time.monotonic()
        if time.monotonic() > end:
            raise LinkError(f"the background process does not start, see {store.HOME / 'daemon.log'}")
        time.sleep(0.1)
    return _dial(**request)


def stop():
    try:
        with _dial(op="quit") as sock:
            _line(sock)
    except (OSError, ValueError):
        pass


def status(wait=0, brick=None, everything=False):
    with dial(op="status", wait=wait, brick=brick, all=everything) as sock:
        return _line(sock)


def follow():
    with dial(op="status", follow=True) as sock:
        while True:
            yield _line(sock)


class Request:
    """A request to the brick"""

    def __init__(self, *words, brick=None, wait=20, detach=False):
        self.sock = dial(op="open", words=[str(w) for w in words], brick=brick, wait=wait, detach=detach)
        answer = _line(self.sock)
        if "error" in answer:
            self.sock.close()
            raise LinkError(answer["error"])
        self.brick, self.transport = answer["brick"], answer["transport"]
        self.result = None

    def send(self, data):
        self.sock.sendall(frame(b"D", data))

    def end(self):
        self.sock.sendall(frame(b"E"))

    def cancel(self):
        self.sock.sendall(frame(b"X"))

    def __iter__(self):
        try:
            while True:
                kind, data = read_frame(self.sock)
                if kind == b"D":
                    yield data
                    continue
                status_, _, self.result = data.decode("utf-8", "replace").partition("\t")
                if status_ != "ok":
                    raise LinkError(self.result)
                return
        except OSError as e:
            raise LinkError("the connection was lost") from e
        finally:
            self.sock.close()

    def read(self):
        return b"".join(self)


class Program:
    """A program that is started on the brick. It does not need the connection: when it is lost, the program goes on
    and this finds it again. Nothing of the output is missing then, only the end of a long one is kept."""

    PATIENCE = 600  # seconds, then the brick is not looked for any more

    def __init__(self, path, *arguments, brick=None, wait=20, terminal="", lost=None, found=None, token=None):
        self.words, self.terminal, self.token = (path, *arguments), terminal, token if token is not None else secrets.token_hex(8)
        self.lost, self.found = lost or (lambda: None), found or (lambda: None)
        self.lock = threading.Lock()
        self.count = 0
        self.result = None
        self.waiting = []  # input that the brick does not have
        self.sure = path is None  # a brick with an older system does not know the request "start"
        self.gone = self.given_up = False
        if path is None:
            self.request = Request("attach", self.token, 0, brick=brick, wait=wait)
        else:
            self.request = Request("start", self.token, terminal, *self.words, brick=brick, wait=wait)
        self.brick, self.transport = self.request.brick, self.request.transport

    def _pass(self, name, data=None):
        with self.lock:
            if not self.sure or self.gone:
                self.waiting.append((name, data))
            if not self.gone:
                try:
                    getattr(self.request, name)(*([] if data is None else [data]))
                except OSError:
                    if self.sure:
                        self.waiting.append((name, data))

    def send(self, data):
        self._pass("send", data)

    def end(self):
        self._pass("end")

    def cancel(self):
        """Stops the program. Without a connection only the waiting ends."""
        with self.lock:
            self.given_up = True
            if not self.gone:
                try:
                    self.request.cancel()
                except OSError:
                    pass

    def _again(self, request):
        with self.lock:
            self.request, self.gone, self.sure = request, False, True
            waiting, self.waiting = self.waiting, []
            for name, data in waiting:
                getattr(request, name)(*([] if data is None else [data]))

    def _find(self):
        with self.lock:
            self.gone = True
        self.lost()
        end = time.monotonic() + self.PATIENCE
        while not self.given_up:
            if time.monotonic() > end:
                raise LinkError("the brick has not come back. If it is on, the program still runs: ev3 attach")
            try:
                request = Request("attach", self.token, self.count, brick=self.brick, wait=2)
                data = iter(request)
                next(data)  # it is empty, the program is there
            except StopIteration:
                continue
            except LinkError as e:
                if "not run any more" in str(e) or "not started from" in str(e):
                    raise LinkError("the program does not run any more, the brick was restarted or got another program") from e
                time.sleep(0.3)
                continue
            self._again(request)
            self.found()
            return data
        raise LinkError("the brick is not connected, so the program was not stopped. Hold Back on the brick to stop it.")

    def __iter__(self):
        data = iter(self.request)
        while True:
            try:
                for part in data:
                    if not self.sure:
                        with self.lock:
                            self.sure, self.waiting = True, []
                    self.count += len(part)
                    yield part
                self.result = self.request.result
                return
            except LinkError as e:
                if not self.sure and "unknown request" in str(e):
                    self._again(Request("run", *self.words, brick=self.brick))
                    self.token = None
                    data = iter(self.request)
                elif "lost" in str(e) and self.token is not None and not self.given_up:
                    data = self._find()
                else:
                    raise


class Connection:
    """A connection to a port of the brick itself. Raises LinkError when nobody listens there."""

    def __init__(self, port, brick=None, wait=20):
        self.request = Request("connect", port, brick=brick, wait=wait)
        self.brick = self.request.brick
        self.data = iter(self.request)
        next(self.data, None)  # it is empty and means that the brick is connected
        self.send, self.end, self.cancel = self.request.send, self.request.end, self.request.cancel

    def __iter__(self):
        return self.data
