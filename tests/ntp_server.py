#!/usr/bin/env python3
"""A small NTP server for plugins/clock's tests: answers on UDP with the PC's time moved by --off seconds, and writes its
port to the ports file once it listens. Runs until killed.
  ntp_server.py <ports file> [--off <seconds>] [--port <port>] [--address <address>] [--bad stratum|cookie]
--bad stratum: answers that it doesn't know the time; --bad cookie: answers as to somebody else's request."""
import argparse
import os
import socket
import struct
import time

parser = argparse.ArgumentParser()
parser.add_argument("ports")
parser.add_argument("--off", type=float, default=0)
parser.add_argument("--port", type=int, default=0)
parser.add_argument("--address", default="127.0.0.1")
parser.add_argument("--bad", choices=("stratum", "cookie"))
args = parser.parse_args()

server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
server.bind((args.address, args.port))
with open(args.ports + ".part", "w") as out:
    out.write(str(server.getsockname()[1]))
os.rename(args.ports + ".part", args.ports)
while True:
    data, sender = server.recvfrom(512)
    # Version 4, or 3, from a client.
    if len(data) < 48 or data[0] & 7 != 3:
        continue
    now = time.time() + args.off + 2208988800
    stamp = struct.pack(">II", int(now) & 0xFFFFFFFF, int(now % 1 * 2**32))
    cookie = b"somebody" if args.bad == "cookie" else data[40:48]
    server.sendto(struct.pack(">BBbb", 0x24, 0 if args.bad == "stratum" else 2, 6, -20) + bytes(12) + stamp + cookie +
                  stamp + stamp, sender)
