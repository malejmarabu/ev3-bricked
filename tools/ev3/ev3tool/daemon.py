"""Runs in the background, keeps the connections and shares them between the editors and the command line.

Bluetooth allows only one connection from a computer to the service of a brick, so all
programs of the computer use this one. It starts by itself and ends when nobody needs it.
"""

import json
import os
import secrets
import socket
import struct
import sys
import threading
import time
import urllib.parse

from . import find, link, store

RANK = {"usb": 0, "wifi": 1, "bluetooth": 2}
IDLE = 15 * 60
LEAVING = 10  # seconds in which a brick that switches off can still answer
FIXED = os.environ.get("EV3_ADDRESS")  # "usb=127.0.0.1:3018 wifi=..." for tests and special networks
BLUETOOTH_PAUSE = 20  # calling a brick that is off disturbs a mouse or headphones


def frame(kind, data=b""):
    return kind + struct.pack(">I", len(data)) + data


def read_exactly(sock, n):
    data = b""
    while len(data) < n:
        part = sock.recv(min(65536, n - len(data)))
        if not part:
            raise OSError("closed")
        data += part
    return data


def read_frame(sock):
    head = read_exactly(sock, 5)
    return head[:1], read_exactly(sock, struct.unpack(">I", head[1:])[0])


class Daemon:
    def __init__(self, version):
        self.version = version
        self.token = secrets.token_hex(16)
        self.links = {}  # serial number -> {transport: Link}
        self.info = {}
        self.problem = ""  # why the last brick could not be used
        self.changed = threading.Condition()
        self.hurry = threading.Event()
        self.clients = 0
        self.last_client = time.monotonic()
        self.waiting = []  # names of the bricks that programs wait for, None for any
        self.followers = 0
        self.battery = {}
        self.leaving = {}  # serial number -> until when a brick that restarts or switches off is not connected again

    # ---------------------------------------------------------------- bricks

    def closed(self, l):
        with self.changed:
            links = self.links.get(getattr(l, "serial", None), {})
            if links.get(l.transport) is l:
                del links[l.transport]
                if not links:
                    self.links.pop(l.serial, None)
            self.changed.notify_all()
        self.hurry.set()

    def best(self, brick=None):
        """The connected brick with this name or number, the preferred one without it"""
        chosen = brick or store.read("settings.json", {}).get("brick")
        found = [min(ls.values(), key=lambda l: RANK[l.transport]) for ls in map(dict, list(self.links.values())) if ls]
        if chosen:  # never another robot than the one that the user wants
            return next((l for l in found if chosen.lower() in (l.serial.lower(), l.name.lower())), None)
        return min(found, key=lambda l: RANK[l.transport], default=None)

    def missing(self):
        """Is a brick that somebody wants not connected?"""
        wanted = {b for b in [*self.waiting, store.read("settings.json", {}).get("brick")] if b}
        return any(not self.best(b) for b in wanted)

    def refresh_battery(self):
        for ls in list(self.links.values()):
            l = min(ls.values(), key=lambda x: RANK[x.transport], default=None)
            if not l:
                continue
            try:
                stream, data = l.open("watch", 10000), b""
                for part in stream:
                    data += part
                    try:
                        b = json.loads(data)["battery"]
                        self.battery[l.serial] = b["percent"] if b["mv"] else None
                    except ValueError:
                        continue
                    stream.cancel()
                    break
            except (link.LinkError, KeyError):
                pass
        with self.changed:
            self.changed.notify_all()

    def attempt(self, transport, address):
        try:
            l = find.connect(transport, address, self.closed)
            if time.monotonic() < self.leaving.get(l.serial, 0):
                return l.close()
            l.request("time", int(time.time()))
            info = json.loads(l.request("info"))
        except link.Denied as e:
            self.problem = str(e)
            return
        except (link.LinkError, ValueError):
            return
        values = {"address": address} if transport == "wifi" else {}
        if transport == "bluetooth" and "." not in address:  # not its network
            values["bluetooth"] = address
        for part in info.get("addresses", "").split():
            name, _, ip = part.partition("=")
            if name.startswith("wlan"):
                values.setdefault("address", ip)
        store.remember(l.serial, **values)
        with self.changed:
            if l.closed:
                return
            links = self.links.setdefault(l.serial, {})
            if transport in links:
                threading.Thread(target=l.close, daemon=True).start()
                return
            links[transport] = l
            self.info[l.serial] = info
            self.problem = ""
            worse = [o for o in links.values() if RANK[o.transport] > RANK[transport] and not o.busy]
            self.changed.notify_all()
        for o in worse:
            o.close()

    def used(self):
        return {(l.transport, l.address) for ls in list(self.links.values()) for l in list(ls.values())}

    def attempt_all(self, targets):
        tries = [threading.Thread(target=self.attempt, args=t, daemon=True) for t in targets - self.used()]
        for t in tries:
            t.start()
        for t in tries:
            t.join()

    def scan(self):
        """Cable and network"""
        rounds, asked = 0, 0
        while True:
            rounds += 1
            known = store.bricks()
            if FIXED:
                targets = {tuple(t.split("=", 1)) for t in FIXED.split()}
            else:
                how = find.direct()
                targets = {(how, find.CABLE)} if how else set()
                if how == "bluetooth" and any("bluetooth" in ls for ls in list(self.links.values())):
                    targets = set()  # one connection over Bluetooth is enough
                if not self.links or self.waiting or self.missing() or rounds % 5 == 0:  # there can be more bricks
                    targets.update(("wifi", b["address"]) for b in known.values() if b.get("address"))
                    # the brick answers on the cable too, that address needs no key
                    targets.update(("wifi", a) for a in find.broadcast() if a != find.CABLE)
            self.attempt_all(targets)
            if self.followers and self.links and (time.monotonic() - asked > 60 or any(s not in self.battery for s in list(self.links))):
                asked = time.monotonic()
                threading.Thread(target=self.refresh_battery, daemon=True).start()
            self.hurry.wait(0.5 if self.waiting else 3)
            self.hurry.clear()

    def scan_bluetooth(self):
        """On its own, because a call to a brick that is off takes several seconds"""
        time.sleep(1)  # the cable is better
        last = 0
        while True:
            # Every call disturbs a mouse or headphones, so there is a pause when nobody waits.
            if (not self.links or self.missing()) and time.monotonic() - last > (3 if self.waiting else BLUETOOTH_PAUSE):
                # One after another, the adapter cannot call more of them. The ones that worked before go first.
                known = {b.get("bluetooth") for b in store.bricks().values()}
                for address in sorted(find.paired(), key=lambda a: a not in known):
                    if (not self.links or self.missing()) and ("bluetooth", address) not in self.used():
                        self.attempt("bluetooth", address)
                last = time.monotonic()
            time.sleep(0.5)

    def wait_for(self, brick, seconds):
        end = time.monotonic() + seconds
        with self.changed:
            self.waiting.append(brick)
            self.hurry.set()
            try:
                while True:
                    l = self.best(brick)
                    if l or time.monotonic() >= end:
                        return l
                    self.changed.wait(end - time.monotonic())
            finally:
                self.waiting.remove(brick)

    def status(self, everything=False):
        """The bricks that can be used now, or also the ones that were connected before"""
        out = []
        chosen = self.best()
        known = store.bricks()
        wanted = store.read("settings.json", {}).get("brick")
        for serial in {**known, **self.links}:
            links = dict(self.links.get(serial, {}))
            l = min(links.values(), key=lambda x: RANK[x.transport], default=None)
            if not l and not everything:
                continue
            info = self.info.get(serial, {})
            out.append({
                "serial": serial,
                "name": l.name if l else known[serial].get("name", serial),
                "connected": bool(l),
                "transport": l.transport if l else None,
                "address": l.address if l else None,
                "current": l is not None and l is chosen,
                "chosen": bool(wanted) and wanted.lower() in (serial.lower(), (l.name if l else known[serial].get("name", "")).lower()),
                "battery": self.battery.get(serial) if l else None,
                "os": info.get("os"),
                "home": info.get("home"),
                "kernel": info.get("kernel"),
            })
        problem = self.problem
        if not chosen and wanted and self.links:
            problem = f"{wanted} is chosen but not connected. Choose another brick or any: ev3 use auto"
        return {"bricks": out, "problem": "" if chosen else problem}

    # ---------------------------------------------------------------- programs of this computer

    def serve(self, sock):
        self.clients += 1
        try:
            sock.settimeout(10)
            line = b""
            while not line.endswith(b"\n") and len(line) < 65536:
                line += read_exactly(sock, 1)
            request = json.loads(line)
            if not secrets.compare_digest(str(request.get("token")), self.token):
                return
            sock.settimeout(None)
            answer = lambda **v: sock.sendall(json.dumps(v).encode() + b"\n")  # noqa: E731
            operation = request["op"]
            if operation == "version":
                answer(version=self.version)
            elif operation == "quit":
                answer(ok=True)
                os._exit(0)
            elif operation == "status":
                self.follow(sock, request)
            elif operation == "open":
                l = self.wait_for(request.get("brick"), request.get("wait", 20))
                if not l:
                    return answer(error=self.status()["problem"] or "no brick was found. Connect the USB cable, or pair the brick "
                                  "with this computer in the Bluetooth settings, and check that it is switched on.")
                try:
                    stream = l.open(*request["words"])
                except link.LinkError as e:
                    return answer(error=str(e))
                answer(ok=True, brick=l.name, transport=l.transport)
                self.relay(sock, stream, request.get("detach"))
        except (OSError, ValueError, KeyError):
            pass
        finally:
            sock.close()
            self.clients -= 1
            self.last_client = time.monotonic()

    def follow(self, sock, request):
        try:
            self.follow_status(sock, request)
        finally:
            self.followers -= bool(request.get("follow"))

    def follow_status(self, sock, request):
        end = time.monotonic() + request.get("wait", 0)
        last = None
        if request.get("follow"):
            self.followers += 1
            self.hurry.set()
            threading.Thread(target=self.until_closed, args=(sock,), daemon=True).start()
        elif request.get("wait"):
            self.wait_for(request.get("brick"), end - time.monotonic())
        while True:
            now = self.status(request.get("all"))
            if now != last:
                sock.sendall(json.dumps(now).encode() + b"\n")
                last = now
            if not request.get("follow"):
                return
            with self.changed:
                self.changed.wait(2)
            if sock.fileno() < 0:
                return

    @staticmethod
    def until_closed(sock):
        try:
            while sock.recv(1024):
                pass
        except OSError:
            pass
        try:
            sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    def relay(self, sock, stream, detach):
        leaves = stream.words[0] == "power"

        def from_client():
            try:
                while True:
                    kind, data = read_frame(sock)
                    if kind == b"D":
                        stream.send(data)
                    elif kind == b"E":
                        stream.end()
                    elif kind == b"X":
                        stream.cancel()
            except link.LinkError:
                pass
            except OSError:
                if stream.result is None and not done.is_set():
                    try:
                        if not detach:
                            stream.cancel()
                    except link.LinkError:
                        pass

        done = threading.Event()
        reader = threading.Thread(target=from_client, daemon=True)
        reader.start()
        try:
            for data in stream:
                sock.sendall(frame(b"D", data))
            result = "ok\t" + stream.result
            if leaves:  # the brick does not say goodbye, so the next command would wait for it in vain
                self.leaving[stream.link.serial] = time.monotonic() + LEAVING
                time.sleep(1.5)
                for l in list(self.links.get(stream.link.serial, {}).values()):
                    l.close()
        except link.LinkError as e:
            result = "error\t" + str(e)
        done.set()
        sock.sendall(frame(b"R", result.encode()))
        # Windows throws the result away when the socket is closed with something unread.
        sock.shutdown(socket.SHUT_WR)
        reader.join(5)

    def run(self):
        server = socket.socket()
        server.bind(("127.0.0.1", 0))
        server.listen(16)
        store.write("daemon.json", {"port": server.getsockname()[1], "token": self.token, "pid": os.getpid()})
        threading.Thread(target=self.scan, daemon=True).start()
        if not FIXED:
            threading.Thread(target=self.scan_bluetooth, daemon=True).start()
        server.settimeout(30)
        while True:
            try:
                sock, _ = server.accept()
            except TimeoutError:
                if self.clients == 0 and time.monotonic() - self.last_client > IDLE:
                    return
                continue
            sock.settimeout(None)
            threading.Thread(target=self.serve, args=(sock,), daemon=True).start()


def only_one():
    """Holds a lock until the end of the process, None when another one has it."""
    store.HOME.mkdir(parents=True, exist_ok=True)
    f = open(store.HOME / "daemon.lock", "w")
    try:
        if sys.platform == "win32":
            import msvcrt

            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl

            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        f.close()
        return None
    return f


def main(version):
    lock = only_one()
    if lock:
        Daemon(version).run()
