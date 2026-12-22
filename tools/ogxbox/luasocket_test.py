#!/usr/bin/env python3
"""luasocket_test.py <monitor socket> <unused>: the host side of tools/ogxbox/socktest: a TCP server on 49900 that answers
"pong" to a line, and a UDP socket on 49901. Waits up to 120 s for the guest's plugin; exits 0 if both were reached."""
import socket, sys, time
tcp = socket.socket(); tcp.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
tcp.bind(("0.0.0.0", 49900)); tcp.listen(1); tcp.settimeout(120)
udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); udp.bind(("0.0.0.0", 49901)); udp.settimeout(30)
ok = True
try:
    c, addr = tcp.accept(); c.settimeout(10)
    line = c.recv(100)
    print("tcp from", addr, line)
    ok &= line == b"hello from lua\n"
    c.sendall(b"pong\n"); time.sleep(1); c.close()
    data, a = udp.recvfrom(100); print("udp", data)
    ok &= data == b"datagram"
except Exception as e:
    print("FAIL", e); ok = False
time.sleep(3)
print("luasocket host side:", "OK" if ok else "FAILED")
sys.exit(0 if ok else 1)
