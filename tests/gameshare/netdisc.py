#!/usr/bin/env python3
"""Net Disc's server (src/gameshare/ags_isvr.c) through NetISO's ISVR protocol, as a console's virtual disc drive
speaks it, against agsd. Run by netdisc.sh:
  netdisc.py <port> <share folder>
The share holds "Alpha Game.iso" (3 MB) at its top and "Beta Game.ISO" (1 MB) two folders down, made by netdisc.sh;
each byte of each is a known function of its offset."""
import socket
import struct
import sys

PORT = int(sys.argv[1])
failures = 0


def check(name, ok):
    global failures
    print(("PASS: " if ok else "FAIL: ") + name)
    if not ok:
        failures += 1


def byte_at(seed, offset):
    return (offset * 7 + seed + (offset >> 11)) & 0xFF


def expected(seed, offset, length, size):
    return bytes(byte_at(seed, o) if o < size else 0 for o in range(offset, offset + length))


def request(cmd, index=0, offset=0, length=0):
    return b"ISVR" + struct.pack(">HHQI", cmd, index, offset, length)


def recv_exactly(sock, n):
    data = b""
    while len(data) < n:
        part = sock.recv(n - len(data))
        if not part:
            raise ConnectionError("closed after %d of %d bytes" % (len(data), n))
        data += part
    return data


def connect():
    sock = socket.create_connection(("127.0.0.1", PORT), timeout=10)
    return sock


s = connect()
s.sendall(request(0))
check("ping is answered ISVRokOK", recv_exactly(s, 8) == b"ISVRokOK")

names = []
for index in range(10):
    s.sendall(request(4, index, 0, 256))
    name = recv_exactly(s, 256).rstrip(b"\0").decode()
    if not name:
        break
    names.append(name)
check("ISOs are listed by index, those in folders too, any case of .iso", sorted(names) == ["Alpha Game.iso", "Beta Game.ISO"])

s.sendall(request(1))
check("nothing mounted: size 0", struct.unpack(">II", recv_exactly(s, 8)) == (0, 2048))
s.sendall(request(3, 0, 0, 4096))
check("nothing mounted: a read is zeros, answered all the same", recv_exactly(s, 4096) == bytes(4096))

path = b"\\Alpha Game.iso\\Mount\0"
s.sendall(request(5, 0, 0, len(path)) + path)
check("mounting by name, as the drive asks, answers 1", struct.unpack(">I", recv_exactly(s, 4)) == (1,))
s.sendall(request(1))
check("its size in 2048-byte sectors", struct.unpack(">II", recv_exactly(s, 8)) == (3 * 1024 * 1024 // 2048, 2048))

s.sendall(request(3, 0, 12345, 70000))
check("a read gives the ISO's bytes, across the server's 64 KB chunks", recv_exactly(s, 70000) == expected(0, 12345, 70000, 3 << 20))

# Four reads in flight, as NetDisc360 keeps them, answered in order.
reads = [(0, 65536), (1 << 20, 65536), (2 << 20, 262144), (3 * (1 << 20) - 1000, 4096)]
s.sendall(b"".join(request(3, 0, o, n) for o, n in reads))
ok = all(recv_exactly(s, n) == expected(0, o, n, 3 << 20) for o, n in reads)
check("reads in flight are answered in turn, past the end with zeros", ok)

s.sendall(request(3, 0, 0, 3 << 20))
check("a 3 MB read in one go, whole", recv_exactly(s, 3 << 20) == expected(0, 0, 3 << 20, 3 << 20))

s.sendall(request(2))
check("type 1 file: 0", struct.unpack(">I", recv_exactly(s, 4)) == (0,))

path = b"\\Missing.iso\\Mount"
s.sendall(request(5, 0, 0, len(path)) + path)
check("an ISO that isn't there answers 0", struct.unpack(">I", recv_exactly(s, 4)) == (0,))
s.sendall(request(1))
check("and the one mounted stays", struct.unpack(">II", recv_exactly(s, 8))[0] == 1536)

path = b"\\[Disable Current ISO]\\Mount"
s.sendall(request(5, 0, 0, len(path)) + path)
check("[Disable Current ISO] unmounts, answering 0", struct.unpack(">I", recv_exactly(s, 4)) == (0,))
s.sendall(request(1))
check("and it's unmounted", struct.unpack(">II", recv_exactly(s, 8))[0] == 0)

# A second connection mounts its own.
t = connect()
path = b"Beta Game.ISO"
t.sendall(request(5, 0, 0, len(path)) + path)
check("a second connection mounts an ISO from a folder", struct.unpack(">I", recv_exactly(t, 4)) == (1,))
t.sendall(request(3, 0, 1000, 5000))
check("and reads it", recv_exactly(t, 5000) == expected(1, 1000, 5000, 1 << 20))
s.sendall(request(1))
check("while the first has none mounted", struct.unpack(">II", recv_exactly(s, 8))[0] == 0)

s.sendall(b"XXXX" + bytes(16))
try:
    gone = s.recv(1) == b""
except (ConnectionError, socket.timeout):
    gone = True
check("a request that isn't ISVR closes the connection", gone)
t.sendall(request(3, 0, 0, 17 << 20))
try:
    gone = t.recv(1) == b""
except (ConnectionError, socket.timeout):
    gone = True
check("a read over 16 MB closes it", gone)

u = connect()
u.sendall(request(0))
check("and the server carries on", recv_exactly(u, 8) == b"ISVRokOK")

print("checks: %d failed" % failures)
sys.exit(1 if failures else 0)
