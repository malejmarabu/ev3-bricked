#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Simulates LEGO EV3 UART sensors on a unix socket (QEMU serial port)."""
import math, select, socket, struct, sys, time

CMD, INFO, DATA = 0x40, 0x80, 0xC0

def msg(kind, cmd, payload, info=None):
    size = 1
    while size < len(payload):
        size *= 2
    body = bytes([kind | int(math.log2(size)) << 3 | cmd])
    if info is not None:
        body += bytes([info])
    body += payload.ljust(size, b"\0")
    c = 0xFF
    for b in body:
        c ^= b
    return body + bytes([c])

MODES = [("COL-REFLECT", 100, "pct", 1, 0), ("COL-AMBIENT", 100, "pct", 1, 0),
         ("COL-COLOR", 8, "col", 1, 0), ("REF-RAW", 1023, "", 2, 1),
         ("RGB-RAW", 1020, "", 3, 1), ("COL-CAL", 65535, "", 4, 1)]

# the others: name, highest value, unit, number of values, type of values
KINDS = [(29, MODES),
         (30, [("US-DIST-CM", 2550, "cm", 1, 1), ("US-DIST-IN", 1003, "inch", 1, 1), ("US-LISTEN", 1, "", 1, 0),
               ("US-SI-CM", 2550, "cm", 1, 1), ("US-SI-IN", 1003, "inch", 1, 1), ("US-DC-CM", 2550, "cm", 1, 1),
               ("US-DC-IN", 1003, "inch", 1, 1)]),
         (32, [("GYRO-ANG", 180, "deg", 1, 1), ("GYRO-RATE", 440, "d/s", 1, 1), ("GYRO-FAS", 2000, "", 1, 1),
               ("GYRO-G&A", 180, "", 2, 1), ("GYRO-CAL", 0, "", 4, 1)]),
         (33, [("IR-PROX", 100, "pct", 1, 0), ("IR-SEEK", 100, "pct", 8, 0), ("IR-REMOTE", 9, "btn", 4, 0),
               ("IR-REM-A", 65535, "", 1, 1), ("IR-S-ALT", 100, "pct", 4, 0), ("IR-CAL", 1023, "", 2, 1)]),
         (99, [("ALL", 100, "", 2, 2), ("FLOAT", 100, "", 1, 3)])]

def handshake(number, MODES):
    out = msg(CMD, 0, bytes([number])) + msg(CMD, 1, bytes([len(MODES) - 1, min(len(MODES) - 1, 2)])) + msg(CMD, 2, struct.pack("<I", 57600))
    for i in reversed(range(len(MODES))):
        name, top, unit, sets, typ = MODES[i]
        out += msg(INFO, i, name.encode(), 0)
        out += msg(INFO, i, struct.pack("<ff", 0, top), 1)
        out += msg(INFO, i, struct.pack("<ff", 0, top), 3)
        if unit:
            out += msg(INFO, i, unit.encode(), 4)
        out += msg(INFO, i, bytes([sets, typ, 4, 0]), 0x80)
    return out + b"\x04"

def main(path):
    for _ in range(600):
        s = socket.socket(socket.AF_UNIX)
        try:
            s.connect(path)
            break
        except OSError:
            s.close()
            time.sleep(0.1)
    log = open(sys.argv[2], "w", buffering=1)
    lives, rx, mode, data, nacks, kind = 0, b"", 0, False, 0, 0
    last = next_tx = quiet = 0.0
    while True:
        r, _, _ = select.select([s], [], [], 0.005)
        now = time.time()
        if r:
            chunk = s.recv(256)
            if not chunk:
                return
            rx += chunk
            last = now
        if rx and not data:
            # The tty echoes the first messages until the test turns that off. An
            # echoed ACK would be "^D", so a real one cannot be mistaken.
            if b"\x04" in rx:
                data, next_tx = True, now + 0.03
                log.write("%.3f ack\n" % now)
            rx = b""
        while rx:
            h = rx[0]
            if h == 0x02:
                rx, nacks = rx[1:], nacks + 1
            elif h & 0xC0 == CMD:
                n = 1 << (h >> 3 & 7)
                if len(rx) < n + 2:
                    break
                frame, rx = rx[:n + 2], rx[n + 2:]
                c = 0xFF
                for b in frame[:-1]:
                    c ^= b
                log.write("%.3f cmd %d len %d sum %s %s\n" % (now, h & 7, n, "ok" if c == frame[-1] else "BAD", frame[1:3].hex()))
                if h & 7 == 3:
                    mode = frame[1]
                elif h & 7 == 4 and frame[1] == 0x77:
                    data, lives, mode, quiet = False, lives + 1, 0, now + 1.0
                elif h & 7 == 4 and frame[1] == 0x78:
                    data, kind, mode, quiet = False, (kind + 1) % len(KINDS), 0, now + 1.0
            else:
                rx = rx[1:]
        if now < quiet or now < next_tx:
            continue
        if not data:
            s.sendall(handshake(*KINDS[kind]))
            next_tx = now + 0.5
        else:
            if last and now - last > 1.5:
                log.write("%.3f watchdog, %d keep-alives\n" % (now, nacks))
                data, mode, last = False, 0, 0
                continue
            if kind:
                name, top, unit, sets, typ = KINDS[kind][1][mode]
                s.sendall(msg(DATA, mode, struct.pack("<%d%s" % (sets, "bhif"[typ]), *[10 * (mode + 1) + i for i in range(sets)])))
            elif mode == 4:
                s.sendall(msg(DATA, 4, struct.pack("<4h", 101, 202, 303, lives)))
            else:
                s.sendall(msg(DATA, mode, b"\x2a"))
            next_tx = now + 0.01

try:
    main(sys.argv[1])
except OSError:
    pass    # QEMU is gone
