"""A connection to ev3link on the brick. The protocol is described in system/ev3link/README.md."""

import hashlib
import hmac
import queue
import secrets
import socket
import struct
import threading
import time
import urllib.parse

from . import store

PORT = 3017  # needs a key
TRUSTED_PORT = 3018  # over the USB cable or a Bluetooth network
CHANNEL = 22  # RFCOMM
CHUNK = 4096  # small, so that other streams do not wait long over Bluetooth
SILENCE = 12  # seconds without any answer
CHUNK = 32768  # a ping after so many bytes of data
WINDOW = 4  # so many pings may wait for an answer


class LinkError(Exception):
    pass


class Denied(LinkError):
    """The brick does not know this computer."""


def _sign(key, *parts):
    return hmac.new(key, b"".join(parts), hashlib.sha256).digest()


class Stream:
    """One request. Iterating gives the data, then result is set."""

    def __init__(self, link, number, words):
        self.link, self.number, self.words = link, number, words
        self.inbox = queue.Queue()
        self.result = None

    def send(self, data):
        for i in range(0, len(data), CHUNK):
            self.link.send(b"D", self.number, data[i : i + CHUNK])

    def end(self):
        self.link.send(b"E", self.number)

    def cancel(self):
        self.link.send(b"X", self.number)

    def __iter__(self):
        while True:
            kind, data = self.inbox.get()
            if kind == b"D":
                yield data
                continue
            status, _, text = data.decode("utf-8", "replace").partition("\t")
            self.result = text
            if status != "ok":
                raise LinkError(text)
            return

    def read(self):
        return b"".join(self)


class Link:
    """transport is "usb", "wifi" or "bluetooth"."""

    def __init__(self, sock, transport, address, on_close=None):
        self.sock, self.transport, self.address = sock, transport, address
        self.on_close = on_close
        self.closed = False
        self.heard = time.monotonic()
        self._streams = {}
        self._next = 0
        self._sent = self._received = 0
        self._lock = threading.Lock()
        self._pings = self._data = 0  # not answered pings, bytes after the last one
        self._answered = threading.Condition()
        self._closing = threading.Lock()
        self._buffer = b""
        sock.settimeout(8)
        try:
            self._greet()
        except (OSError, ValueError, IndexError) as e:
            sock.close()
            raise LinkError(f"no EV3 with Bricked OS: {e}") from e
        except LinkError:
            sock.close()
            raise
        sock.settimeout(None)
        threading.Thread(target=self._read, daemon=True).start()
        threading.Thread(target=self._ping, daemon=True).start()

    def _line(self):
        while b"\n" not in self._buffer:
            part = self.sock.recv(1024)
            if not part or len(self._buffer) > 4096:
                raise ValueError("wrong answer")
            self._buffer += part
        line, self._buffer = self._buffer.split(b"\n", 1)
        return line.decode("utf-8")

    def _greet(self):
        words = self._line().split(" ")
        if words[:2] != ["EV3LINK", "1"]:
            raise ValueError("wrong answer")
        self.serial, self.name = words[2], urllib.parse.unquote(words[3])
        mine = secrets.token_bytes(16)
        nonces = bytes.fromhex(words[4]) + mine
        number, name = store.computer()
        key = bytes.fromhex(store.bricks().get(self.serial, {}).get("key", ""))
        proof = _sign(key, b"computer", nonces, number.encode()).hex() if key else "-"
        hello = f"HELLO {number} {urllib.parse.quote(name)} {mine.hex()} {proof}\n"
        self.sock.sendall(hello.encode())
        answer = self._line().split(" ")
        if answer[0] == "OK" and key:
            if not hmac.compare_digest(answer[1], _sign(key, b"brick", nonces).hex()):
                raise LinkError("this is not the brick that it claims to be")
        elif answer[0] == "KEY" and self.transport != "wifi":
            key = bytes.fromhex(answer[1])
            if len(key) != 32:
                raise ValueError("wrong key")
        else:
            raise Denied(f"{self.name} does not know this computer. Connect it once with the USB cable or Bluetooth.")
        store.remember(self.serial, name=self.name, key=key.hex())
        self._sign_out = hmac.new(_sign(key, b"to brick", nonces), digestmod=hashlib.sha256)
        self._sign_in = hmac.new(_sign(key, b"to computer", nonces), digestmod=hashlib.sha256)

    @staticmethod
    def _tag(base, count, head, data):
        h = base.copy()
        h.update(struct.pack(">I", count) + head + data)
        return h.digest()[:8]

    def _window(self, size):
        """A slow connection must not collect more data than it can send soon. Otherwise the brick
        would answer a ping only after all of them and seem to be gone."""
        with self._answered:
            self._data += size
            if self._data < CHUNK:
                return
            self._data = 0
        self.send(b"P", 0)
        with self._answered:
            self._answered.wait_for(lambda: self._pings <= WINDOW or self.closed)

    def send(self, kind, number, data=b""):
        if kind == b"D":
            self._window(len(data))
        elif kind == b"P":
            with self._answered:
                self._pings += 1
        head = kind + struct.pack(">HH", number, len(data))
        try:
            with self._lock:
                self.sock.sendall(head + data + self._tag(self._sign_out, self._sent, head, data))
                self._sent += 1
        except OSError as e:
            self.close()
            raise LinkError("the connection was lost") from e

    def open(self, *words):
        """Starts a request."""
        text = "\t".join(urllib.parse.quote(str(w), safe="/ ") for w in words)
        with self._lock:
            while True:
                self._next = self._next % 65535 + 1
                if self._next not in self._streams:
                    break
            stream = self._streams[self._next] = Stream(self, self._next, words)
            if self.closed:
                raise LinkError("the connection was lost")
        self.send(b"O", stream.number, text.encode())
        return stream

    def request(self, *words):
        return self.open(*words).read()

    @property
    def busy(self):
        return bool(self._streams)

    def _exactly(self, n):
        while len(self._buffer) < n:
            part = self.sock.recv(65536)
            if not part:
                raise OSError("closed")
            self.heard = time.monotonic()
            self._buffer += part
        data, self._buffer = self._buffer[:n], self._buffer[n:]
        return data

    def _read(self):
        try:
            while True:
                head = self._exactly(5)
                number, size = struct.unpack(">HH", head[1:])
                data = self._exactly(size)
                if not hmac.compare_digest(self._exactly(8), self._tag(self._sign_in, self._received, head, data)):
                    raise OSError("wrong signature")
                self._received += 1
                kind = head[:1]
                if kind == b"P":
                    with self._answered:
                        self._pings -= 1
                        self._answered.notify_all()
                stream = self._streams.get(number)
                if stream and kind in (b"D", b"R"):
                    if kind == b"R":
                        del self._streams[number]
                    stream.inbox.put((kind, data))
        except OSError:
            self.close()

    def _ping(self):
        while not self.closed:
            time.sleep(4)
            if time.monotonic() - self.heard > SILENCE:
                return self.close()
            try:
                self.send(b"P", 0)
            except LinkError:
                return

    def close(self):
        with self._closing:
            if self.closed:
                return
            self.closed = True
        with self._answered:
            self._answered.notify_all()
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.sock.close()
        for stream in list(self._streams.values()):
            stream.inbox.put((b"R", b"error\tthe connection was lost"))
        self._streams.clear()
        if self.on_close:
            self.on_close(self)

