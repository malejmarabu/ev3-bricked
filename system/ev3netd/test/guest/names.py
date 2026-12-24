# Asks for <name> by multicast DNS and with the search of the Java class BrickFinder.
import socket, struct, sys

name, host = sys.argv[1], sys.argv[2]
question = b"".join(bytes([len(p)]) + p.encode() for p in name.split(".")) + b"\0"
found = 0
for port in (0, 5353):  # a simple resolver and a real mDNS client
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", port))
    own = [i for i in socket.if_nameindex() if i[1] != "lo"][-1][0]
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, struct.pack("4s4si", b"\0" * 4, b"\0" * 4, own))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP,
                 struct.pack("4s4si", socket.inet_aton("224.0.0.251"), b"\0" * 4, own))
    s.settimeout(3)
    s.sendto(struct.pack(">6H", 7 if not port else 0, 0, 1, 0, 0, 0) + question + struct.pack(">2H", 1, 1),
             ("224.0.0.251", 5353))
    try:
        while True:
            data, peer = s.recvfrom(1500)
            if data[2] & 0x80:
                break
        found += socket.inet_ntoa(data[-4:]) == "10.0.1.1"
    except OSError as e:
        print("mDNS, port", port, e)
    s.close()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("", 0))
s.settimeout(3)
s.sendto(b"find * 10.0.1.10 %d 2" % s.getsockname()[1], ("10.0.1.1", 3016))
try:
    found += s.recv(100).decode() == host
except OSError as e:
    print("discovery", e)
sys.exit(found != 3)
