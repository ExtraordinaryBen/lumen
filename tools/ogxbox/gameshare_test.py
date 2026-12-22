#!/usr/bin/env python3
"""gameshare_test.py <monitor.sock>: Game Share's node in xemu, against a real second node. Lumen's own lgsd runs on this host
as another console; the guest is told to announce to 10.0.2.2, which is this host as xemu's NAT shows it. This checks that
lgsd discovers the console, lists its games with their names and title IDs, and downloads one from it over lwIP, which lgsd
verifies and this compares byte for byte with the file on E:. The guest's transfer port (49701) is forwarded through xemu's
monitor. With no lgsd (LGSD, or build/host/gameshare/lgsd), it only checks the guest's HELLO packets. Prints PASS or FAIL
lines; exits 1 on any failure. Run by test-net.sh gameshare."""
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.parse
import urllib.request

fails = 0


def check(name, ok, detail=""):
    global fails
    print(("PASS: " if ok else "FAIL: ") + name + ("" if ok or not detail else "  (" + str(detail) + ")"))
    if not ok:
        fails += 1


def monitor(path):
    for _ in range(40):
        try:
            s = socket.socket(socket.AF_UNIX)
            s.settimeout(10)
            s.connect(path)
            s.recv(4096)
            return s
        except OSError:
            time.sleep(2)
    sys.exit("the monitor never answered")


def forward(s, port):
    s.sendall(("hostfwd_add tcp::%d-:%d\n" % (port, port)).encode())
    time.sleep(1)
    s.recv(4096)


def api(port, path, data=None):
    request = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data)
    with urllib.request.urlopen(request, timeout=10) as r:
        return json.loads(r.read())


root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
lgsd = os.environ.get("LGSD", os.path.join(root, "build", "host", "gameshare", "lgsd"))
fixtures = os.environ.get("GAMES", os.path.join(root, "build", "ogxbox", "games"))
mon = monitor(sys.argv[1])
forward(mon, 49701)  # the guest's transfer port, which lgsd connects to at the address it saw the announcements from

if not os.path.exists(lgsd):
    # No second node: only that the console's HELLO packets arrive (magic "LGS1", version 5, type 1).
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    udp.bind(("0.0.0.0", 49700))
    udp.settimeout(2)
    packet = None
    for _ in range(45):
        try:
            data, _ = udp.recvfrom(4096)
        except socket.timeout:
            continue
        if data[:4] == b"LGS1":
            packet = data
            break
    check("the node announces itself to the host", packet is not None)
    if packet:
        _, version, kind, _, length, sender, _ = struct.unpack("<4sBBHIQI", packet[:24])
        check("it is a Game Share HELLO, version 5", version == 5 and kind == 1, (version, kind))
        check("its length field is the whole datagram's", length == len(packet), (length, len(packet)))
        check("it has a sender id", sender != 0)
    print("Game Share: %d failed" % fails if fails else "Game Share: all checks passed")
    sys.exit(1 if fails else 0)

work = tempfile.mkdtemp(prefix="lgsd-")
share = os.path.join(work, "share")
os.makedirs(share)
node = subprocess.Popen([lgsd, "--name", "host-node", "--share", share, "--udp-port", "49700", "--tcp-port", "49711",
                         "--http-port", "49712", "--netdisc-port", "0", "--rescan", "0"],
                        stdout=open(os.path.join(work, "lgsd.log"), "w"), stderr=subprocess.STDOUT)
try:
    peers = []
    for _ in range(60):  # the console boots, gets an address by DHCP, scans its games, then announces
        try:
            peers = api(49712, "/api/peers")["peers"]
        except OSError:
            peers = []
        if peers:
            break
        time.sleep(2)
    check("a second node discovers the original Xbox", len(peers) == 1, peers)
    if peers:
        print("peer:", peers[0])
        check("it counts the console's games", peers[0].get("games") == 9, peers[0].get("games"))

    games = []
    for _ in range(20):
        games = api(49712, "/api/games")["games"]
        if len(games) >= 9:
            break
        time.sleep(2)
    titles = sorted(g["title"] for g in games)
    print("games:", titles)
    check("it lists the nine games", len(games) == 9, len(games))
    check("with their names from the XBEs' certificates", "Halo: Combat Evolved" in titles and "Launch Test" in titles, titles)
    check("and their title IDs", any(g.get("title_id") == "4D530004" for g in games), [g.get("title_id") for g in games])

    wanted = next((g for g in games if g["title"] == "Launch Test"), None)
    check("Launch Test is on offer", wanted is not None)
    if wanted:
        api(49712, "/api/download/start", urllib.parse.urlencode({"id": wanted["id"]}).encode())
        state = {}
        for _ in range(60):
            state = api(49712, "/api/download")
            if state.get("state") in ("done", "failed"):
                break
            time.sleep(1)
        print("download:", {k: state.get(k) for k in ("state", "percent", "received", "size", "error")})
        check("the download finishes", state.get("state") == "done", state)
        got = None
        for d, _, files in os.walk(share):
            if "default.xbe" in files:
                got = os.path.join(d, "default.xbe")
        original = os.path.join(fixtures, "LaunchTest", "default.xbe")
        same = got is not None and os.path.exists(original) and open(got, "rb").read() == open(original, "rb").read()
        check("the file that came is the one on the console's E:", same, got)
finally:
    node.terminate()
    node.wait(timeout=10)
    log = open(os.path.join(work, "lgsd.log")).read()
    if fails:
        print("---- lgsd.log ----\n" + log[-1500:])
    shutil.rmtree(work, ignore_errors=True)

print("Game Share: %d failed" % fails if fails else "Game Share: all checks passed")
sys.exit(1 if fails else 0)
