"""Looks for bricks: on the USB cable, in the network and among the paired Bluetooth devices."""

import pathlib
import re
import socket
import subprocess
import sys
import time

from . import link, store

CABLE = "10.0.1.1"  # the brick on USB and in its Bluetooth network
FIND_PORT = 3016
LEGO = "001653"  # the first half of Bluetooth addresses


def local_addresses():
    found = {"0.0.0.0"}
    try:
        found.update(a[4][0] for a in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET))
    except OSError:
        pass
    return [a for a in found if not a.startswith("127.")]


def bluetooth_network(address):
    """Does this address of the computer belong to a Bluetooth network (PAN)?"""
    try:
        if sys.platform == "win32":
            import winreg

            cards = r"SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}"
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, cards) as key:
                for i in range(winreg.QueryInfoKey(key)[0]):
                    try:
                        with winreg.OpenKey(key, winreg.EnumKey(key, i)) as card:
                            if winreg.QueryValueEx(card, "MatchingDeviceId")[0].lower() != r"bth\ms_bthpan":
                                continue
                            number = winreg.QueryValueEx(card, "NetCfgInstanceId")[0]
                        settings = r"SYSTEM\CurrentControlSet\Services\Tcpip\Parameters\Interfaces" + "\\" + number
                        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, settings) as card:
                            if winreg.QueryValueEx(card, "DhcpIPAddress")[0] == address:
                                return True
                    except OSError:  # a card without these values, or one that only the system can read
                        continue
        elif sys.platform == "linux":
            import fcntl

            for card in pathlib.Path("/sys/class/net").iterdir():
                if "DEVTYPE=bluetooth" in (card / "uevent").read_text():
                    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
                        answer = fcntl.ioctl(s, 0x8915, card.name.encode().ljust(256, b"\0"))  # SIOCGIFADDR
                    if socket.inet_ntoa(answer[20:24]) == address:
                        return True
    except OSError:
        pass
    return False


def direct():
    """How 10.0.1.1 is reached: "usb", "bluetooth" (a network, PAN), or None when it is not a brick"""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.connect((CABLE, 9))  # sends nothing
            address = s.getsockname()[0]
        except OSError:
            return None
    if not address.startswith("10.0.1."):
        return None
    return "bluetooth" if bluetooth_network(address) else "usb"


def broadcast(seconds=1.0):
    """Addresses of bricks that answer in the local network"""
    socks = []
    for address in local_addresses():
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            s.bind((address, 0))
            s.setblocking(False)
            port = s.getsockname()[1]
            s.sendto(f"find * {address} {port} 1".encode(), ("255.255.255.255", FIND_PORT))
            socks.append(s)
        except OSError:
            s.close()
    found = set()
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        for s in socks:
            try:
                found.add(s.recvfrom(512)[1][0])
            except OSError:
                pass
        time.sleep(0.05)
    for s in socks:
        s.close()
    return found


def paired():
    """Bluetooth address and name of the paired bricks"""
    if not hasattr(socket, "AF_BLUETOOTH"):
        return {}
    devices = {}
    if sys.platform == "win32":
        import winreg

        path = r"SYSTEM\CurrentControlSet\Services\BTHPORT\Parameters"
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path + r"\Devices") as key:
                for i in range(winreg.QueryInfoKey(key)[0]):
                    number = winreg.EnumKey(key, i)
                    with winreg.OpenKey(key, number) as device:
                        try:
                            name = winreg.QueryValueEx(device, "Name")[0]
                        except OSError:
                            continue
                        devices[number] = bytes(name).split(b"\0")[0].decode("utf-8", "replace")
        except OSError:
            pass
    else:
        for arguments in (["devices", "Paired"], ["paired-devices"]):
            try:
                text = subprocess.run(["timeout", "5", "bluetoothctl", *arguments], capture_output=True, text=True, timeout=6).stdout
            except (OSError, subprocess.SubprocessError):
                break
            for address, name in re.findall(r"^Device (\S+) (.*)$", text, re.M):
                devices[address.replace(":", "").lower()] = name
    known = {b.get("bluetooth") for b in store.bricks().values()}
    return {a: n for a, n in devices.items() if a.startswith(LEGO) or a in known or n.lower().startswith("ev3")}


def connect(transport, address, on_close=None):
    """Opens a Link, raises LinkError."""
    try:
        if transport == "bluetooth" and "." not in address:
            sock = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_RFCOMM)
            sock.settimeout(12)
            sock.connect((":".join(address[i : i + 2] for i in range(0, 12, 2)).upper(), link.CHANNEL))
        else:
            host, _, port = address.partition(":")
            port = int(port) if port else link.TRUSTED_PORT if transport != "wifi" else link.PORT
            sock = socket.create_connection((host, port), 2)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    except OSError as e:
        try:
            sock.close()
        except UnboundLocalError:
            pass
        raise link.LinkError(str(e)) from e
    return link.Link(sock, transport, address, on_close)
