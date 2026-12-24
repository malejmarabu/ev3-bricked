"""Connects the serial ports of two virtual machines to btvirt.

btvirt loses packets that arrive in pieces, as they do from a serial port, so this
puts them together. usage: h4proxy.py <btvirt socket> <own socket>...
"""
import asyncio
import os
import sys

# packet type: (size of the header, where the length is, size of the length)
TYPES = {1: (3, 2, 1), 2: (4, 2, 2), 3: (3, 2, 1), 4: (2, 1, 1), 5: (4, 2, 2)}


async def copy(reader, writer):
    while True:
        kind = await reader.readexactly(1)
        size, at, count = TYPES[kind[0]]
        header = await reader.readexactly(size)
        length = int.from_bytes(header[at:at + count], "little")
        if kind[0] == 5:
            length &= 0x3FFF
        writer.write(kind + header + await reader.readexactly(length))
        await writer.drain()


async def main():
    async def connected(reader, writer):
        far_reader, far_writer = await asyncio.open_unix_connection(sys.argv[1])
        try:
            await asyncio.gather(copy(reader, far_writer), copy(far_reader, writer))
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        for w in (writer, far_writer):
            w.close()

    for path in sys.argv[2:]:
        if os.path.exists(path):
            os.unlink(path)
        await asyncio.start_unix_server(connected, path)
    await asyncio.Event().wait()


asyncio.run(main())
