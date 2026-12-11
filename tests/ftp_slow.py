#!/usr/bin/env python3
"""Holds an FTP upload open for a few seconds, slowly, so a test can start a game while a transfer runs (docs/FTP.md):
  tests/ftp_slow.py <port> <user> <password> <seconds>
Prints "stored" when the upload went through, "cut" when the server ended it."""
import ftplib
import socket
import sys
import time

port, user, password, seconds = int(sys.argv[1]), sys.argv[2], sys.argv[3], float(sys.argv[4])
ftp = ftplib.FTP()
ftp.connect("127.0.0.1", port, timeout=10)
ftp.login(user, password)
ftp.voidcmd("TYPE I")
connection = ftp.transfercmd("STOR slow.bin")
end = time.time() + seconds
try:
    while time.time() < end:
        connection.sendall(b"x" * 1000)
        time.sleep(0.1)
    connection.close()
    ftp.voidresp()
    print("stored", flush=True)
except (OSError, ftplib.Error):
    print("cut", flush=True)
