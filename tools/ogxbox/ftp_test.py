#!/usr/bin/env python3
"""ftp_test.py <monitor.sock> <host-port>: a real FTP session against Lumen's server in xemu: login, list the drives, make a
folder, upload a 300 KB file, download it and compare, resume a download, rename, delete. xemu's NAT only reaches the guest
through forwards, so this adds them through xemu's monitor: the control port first, and each passive data port as the
server announces it. Prints one PASS or FAIL line a check; exits 1 on any failure. Run by test-net.sh."""
import ftplib
import hashlib
import io
import os
import re
import socket
import sys
import time

monitor_path, port = sys.argv[1], int(sys.argv[2])
host = "127.0.0.1"
fails = 0


class Monitor:
    """xemu's QEMU monitor: its socket appears before xemu answers on it."""

    def __init__(self, path):
        for _ in range(40):
            try:
                self.s = socket.socket(socket.AF_UNIX)
                self.s.settimeout(10)
                self.s.connect(path)
                self.s.recv(4096)
                return
            except OSError:
                time.sleep(2)
        sys.exit("the monitor never answered")

    def run(self, command):
        self.s.sendall((command + "\n").encode())
        time.sleep(0.6)
        text = re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", self.s.recv(65536).decode(errors="replace"))
        return [l for l in text.splitlines() if l.strip() and not l.startswith(command[:8]) and "(qemu)" not in l]

    def forward(self, guest_port):
        return self.run("hostfwd_add tcp::%d-:%d" % (guest_port, guest_port))


monitor = Monitor(monitor_path)


class Ftp(ftplib.FTP):
    """Passive mode, with the data port forwarded as it's announced."""

    def makepasv(self):
        _, data_port = super().makepasv()
        monitor.forward(data_port)
        return host, data_port


def check(name, ok, detail=""):
    global fails
    print(("PASS: " if ok else "FAIL: ") + name + ("" if ok or not detail else "  (" + str(detail) + ")"))
    if not ok:
        fails += 1


print("forward the control port:", monitor.run("hostfwd_add tcp::%d-:21" % port) or "ok")
ftp = Ftp()
for attempt in range(40):  # the guest's network and server come up some seconds after the console boots
    try:
        ftp.connect(host, port, timeout=10)
        break
    except OSError as e:
        time.sleep(2)
else:
    print("FAIL: never connected to the FTP server")
    sys.exit(1)
check("the server greets us", ftp.getwelcome().startswith("220"), ftp.getwelcome())
try:
    ftp.login("xbox", "xbox")
    check("logs in as xbox", True)
except ftplib.all_errors as e:
    check("logs in as xbox", False, e)
    sys.exit(1)
# A wrong password is refused, on a connection of its own (a USER ends the login the connection had).
bad = ftplib.FTP()
bad.connect(host, port, timeout=10)
try:
    bad.login("xbox", "wrong")
    check("a wrong password is refused", False)
except ftplib.error_perm:
    check("a wrong password is refused", True)
bad.close()

root = ftp.nlst()
print("root:", root)
check("the root lists the drives", len(root) > 0, root)
drive = "E" if "E" in root else (root[0] if root else "")
ftp.cwd("/" + drive.lstrip("/"))
check("can enter " + drive, True)
games = None
try:
    ftp.cwd("Games")
    games = ftp.nlst()
    check("E:\\Games is listed with the fixture games", "LaunchTest" in games or len(games) >= 3, games)
    ftp.cwd("..")
except ftplib.all_errors as e:
    check("E:\\Games is listed", False, e)

blob = os.urandom(300 * 1024)
try:
    ftp.mkd("ftptest")
    check("MKD makes a folder", "ftptest" in ftp.nlst())
    ftp.cwd("ftptest")
    ftp.storbinary("STOR blob.bin", io.BytesIO(blob))
    check("STOR uploads 300 KB", ftp.size("blob.bin") == len(blob), ftp.size("blob.bin"))
    got = io.BytesIO()
    ftp.retrbinary("RETR blob.bin", got.write)
    check("RETR returns the same bytes", hashlib.sha256(got.getvalue()).digest() == hashlib.sha256(blob).digest())
    part = io.BytesIO()
    ftp.retrbinary("RETR blob.bin", part.write, rest=200 * 1024)
    check("REST resumes a download", part.getvalue() == blob[200 * 1024:])
    ftp.rename("blob.bin", "moved.bin")
    check("RNFR/RNTO renames", "moved.bin" in ftp.nlst() and "blob.bin" not in ftp.nlst())
    ftp.delete("moved.bin")
    ftp.cwd("..")
    ftp.rmd("ftptest")
    check("DELE and RMD clean up", "ftptest" not in ftp.nlst())
except ftplib.all_errors as e:
    check("the upload, download and clean-up", False, e)
try:
    ftp.quit()
except ftplib.all_errors:
    pass
print("FTP: %d failed" % fails if fails else "FTP: all checks passed")
sys.exit(1 if fails else 0)
