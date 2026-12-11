#!/usr/bin/env python3
"""Drives Lumen's FTP server (docs/FTP.md) the way clients do, with Python's ftplib: logging in, listings, transfers in
passive and active mode, resuming, renaming, deleting, folders, paths that try to leave the root, and the limits.
Prints PASS or FAIL for each check; exits 1 if any failed.

  tests/ftp_client.py <port> <root folder the server shows> <user> <password>
"""
import ftplib
import hashlib
import os
import socket
import sys
import time

port, root, user, password = int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4]
failures = 0


def check(name, ok, detail=""):
    global failures
    print(("PASS: " if ok else "FAIL: ") + name + ("" if ok or not detail else " (" + str(detail) + ")"), flush=True)
    if not ok:
        failures += 1


def connect(login=True):
    ftp = ftplib.FTP()
    ftp.connect("127.0.0.1", port, timeout=15)
    if login:
        ftp.login(user, password)
    return ftp


def reply_code(action):
    try:
        action()
    except ftplib.error_perm as e:
        return str(e)[:3]
    except ftplib.error_temp as e:
        return str(e)[:3]
    return "ok"


def fetch(ftp, path, rest=None):
    data = bytearray()
    ftp.retrbinary("RETR " + path, data.extend, rest=rest)
    return bytes(data)


def store(ftp, path, data, rest=None):
    import io
    ftp.storbinary("STOR " + path, io.BytesIO(data), rest=rest)


# Logging in: a wrong password is refused, and the third wrong one ends the connection; nothing works before a login.
ftp = connect(login=False)
check("the greeting says what it is", "Lumen" in ftp.getwelcome(), ftp.getwelcome())
check("nothing works before a login", reply_code(lambda: ftp.retrlines("LIST")) == "530")
check("a wrong password is refused", reply_code(lambda: ftp.login(user, "wrong")) == "530")
check("so is a wrong user", reply_code(lambda: ftp.login("nobody", password)) == "530")
check("the third wrong login ends the connection", reply_code(lambda: ftp.login(user, "wrong again")) == "421")
ftp.close()

ftp = connect()
check("the right login gets in", True)
check("PWD is the root", ftp.pwd() == "/", ftp.pwd())
check("SYST answers", "UNIX" in ftp.voidcmd("SYST"))
feat = ftp.sendcmd("FEAT")
check("FEAT lists what's there", "MLSD" in feat and "EPSV" in feat and "REST STREAM" in feat and "UTF8" in feat, feat)
check("an unknown command is refused", reply_code(lambda: ftp.voidcmd("FROB")) == "502")
check("NOOP answers", ftp.voidcmd("NOOP").startswith("200"))
check("OPTS UTF8 is taken", ftp.voidcmd("OPTS UTF8 ON").startswith("200"))
check("SITE CHMOD is taken and ignored", ftp.voidcmd("SITE CHMOD 755 x").startswith("200"))

# Folders and files, passive mode.
ftp.mkd("up load")
check("MKD makes a folder, spaces and all", os.path.isdir(os.path.join(root, "up load")))
check("a folder that's there can't be made again", reply_code(lambda: ftp.mkd("up load")) == "550")
ftp.cwd("up load")
check("CWD goes in", ftp.pwd() == "/up load", ftp.pwd())
big = os.urandom(3 * 1024 * 1024 + 123)
start = time.time()
store(ftp, "big file.bin", big)
took = time.time() - start
check("STOR writes a file, the same bytes", open(os.path.join(root, "up load", "big file.bin"), "rb").read() == big)
check("SIZE says how big", ftp.size("big file.bin") == len(big))
back = fetch(ftp, "big file.bin")
check("RETR reads it back, the same bytes", hashlib.sha256(back).digest() == hashlib.sha256(big).digest())
print("note: 3 MB up in %.2f s" % took, flush=True)
check("MDTM gives a time", ftp.voidcmd("MDTM big file.bin")[4:].isdigit())
check("RETR from an offset sends the rest", fetch(ftp, "big file.bin", rest=1000000) == big[1000000:])
store(ftp, "big file.bin", big[:2000] + b"tail", rest=len(big[:2000]) - 0) if False else None
part = big[:500000]
store(ftp, "part.bin", part)
store(ftp, "part.bin", big[500000:900000], rest=500000)
check("STOR from an offset carries on a file", open(os.path.join(root, "up load", "part.bin"), "rb").read() == big[:900000])
ftp.voidcmd("TYPE I")
import io
ftp.storbinary("APPE part.bin", io.BytesIO(b"more"))
check("APPE appends", ftp.size("part.bin") == 900004)
store(ftp, "empty.txt", b"")
check("an empty file can be sent", ftp.size("empty.txt") == 0)

# Listings.
names = ftp.nlst()
check("NLST lists the names, sorted", names == sorted(names, key=str.lower) and "big file.bin" in names, names)
lines = []
ftp.retrlines("LIST", lines.append)
check("LIST gives ls -l lines", any(l.startswith("-rw-r--r--") and l.endswith("big file.bin") and str(len(big)) in l for l in lines), lines)
check("LIST -a is taken as LIST", len(ftp.nlst("-a")) == len(names))
facts = []
ftp.retrlines("MLSD", facts.append)
check("MLSD gives facts", any("type=file;size=%d;modify=" % len(big) in f and f.endswith(" big file.bin") for f in facts), facts)
ftp.cwd("/")
lines = []
ftp.retrlines("LIST", lines.append)
check("LIST shows folders with d", any(l.startswith("drwxr-xr-x") and l.endswith("up load") for l in lines), lines)
check("LIST of a file names that file", len(ftp.nlst("up load/big file.bin")) == 1)
check("a list of a place that isn't there is refused", reply_code(lambda: ftp.nlst("nowhere")) == "550")

# Renaming, deleting, removing.
ftp.cwd("up load")
ftp.rename("empty.txt", "renamed.txt")
check("RNFR and RNTO rename", os.path.exists(os.path.join(root, "up load", "renamed.txt")) and not os.path.exists(os.path.join(root, "up load", "empty.txt")))
check("a rename onto a file that's there is refused", reply_code(lambda: ftp.rename("renamed.txt", "part.bin")) == "550")
check("a rename of what isn't there is refused", reply_code(lambda: ftp.rename("ghost", "x")) == "550")
check("RNTO without RNFR is refused", reply_code(lambda: ftp.voidcmd("RNTO x")) == "503")
ftp.delete("renamed.txt")
check("DELE deletes a file", not os.path.exists(os.path.join(root, "up load", "renamed.txt")))
check("DELE won't delete a folder", reply_code(lambda: ftp.delete("/up load")) == "550")
check("a missing file can't be deleted", reply_code(lambda: ftp.delete("ghost")) == "550")
ftp.cwd("/")
check("RMD won't remove a folder with files in", reply_code(lambda: ftp.rmd("up load")) == "550")
ftp.mkd("empty dir")
ftp.rmd("empty dir")
check("RMD removes an empty folder", not os.path.exists(os.path.join(root, "empty dir")))
check("RETR of a folder is refused", reply_code(lambda: fetch(ftp, "up load")) == "550")
check("RETR of what isn't there is refused", reply_code(lambda: fetch(ftp, "ghost")) == "550")
check("CWD to a file is refused", reply_code(lambda: ftp.cwd("up load/part.bin")) == "550")

# Paths that try to leave the root stay in it.
ftp.cwd("/")
ftp.cwd("/../..")
check("CWD /../.. stays at the root", ftp.pwd() == "/", ftp.pwd())
check("CDUP at the root stays there", ftp.voidcmd("CDUP").startswith("250") and ftp.pwd() == "/")
outside = os.path.join(os.path.dirname(root.rstrip("/")), "escaped.txt")
store(ftp, "../../escaped.txt", b"x")
check("STOR ../../x puts the file in the root, not above it", os.path.exists(os.path.join(root, "escaped.txt")) and not os.path.exists(outside))
ftp.delete("escaped.txt")
check("a path with a backslash is refused", reply_code(lambda: ftp.cwd("up load\\..")) == "550")
check("a path with a drive in it is refused", reply_code(lambda: fetch(ftp, "c:/windows/win.ini")) == "550")

# Active mode: the server connects to the client.
ftp.set_pasv(False)
check("active mode (PORT) sends a file", fetch(ftp, "up load/big file.bin") == big)
store(ftp, "up load/active.bin", big[:100000])
check("and receives one", open(os.path.join(root, "up load", "active.bin"), "rb").read() == big[:100000])
lines = []
ftp.retrlines("LIST up load", lines.append)
check("and lists", any(l.endswith("active.bin") for l in lines))
ftp.set_pasv(True)
# PORT to some other machine is refused.
check("PORT to another address is refused", reply_code(lambda: ftp.voidcmd("PORT 8,8,8,8,4,1")) == "500")
check("PORT with nonsense is refused", reply_code(lambda: ftp.voidcmd("PORT 1,2,3")) == "501")

# EPSV: the answer's shape, and a connection to the port.
epsv = ftp.sendcmd("EPSV")
check("EPSV answers in the extended form", epsv.startswith("229") and "(|||" in epsv, epsv)
port_number = int(epsv.split("|||")[1].split("|")[0])
data_socket = socket.create_connection(("127.0.0.1", port_number), timeout=5)
lines = []
ftp.sendcmd("TYPE A")
ftp.putcmd("NLST up load")
resp = ftp.getresp()
data = b""
while True:
    chunk = data_socket.recv(4096)
    if not chunk:
        break
    data += chunk
data_socket.close()
ftp.getresp() if not resp.startswith("226") else None
check("a listing comes over the EPSV connection", b"big file.bin" in data, data[:100])
ftp.voidcmd("TYPE I")

# Several clients at once, and a limit.
clients = [connect() for _ in range(2)]
check("three clients can be on at once", all(c.pwd() == "/" for c in clients + [ftp]))
check("one transfers while the others are idle", fetch(clients[0], "up load/big file.bin") == big)
fourth = ftplib.FTP()
try:
    fourth.connect("127.0.0.1", port, timeout=10)
    refused = False
except ftplib.error_temp as e:
    refused = str(e).startswith("421")
check("a fourth is told there are too many", refused)
for c in clients:
    c.quit()
check("QUIT ends it politely", True)

# Cleaning up what the test made.
for name in os.listdir(os.path.join(root, "up load")):
    os.unlink(os.path.join(root, "up load", name))
ftp.rmd("up load")
ftp.quit()
sys.exit(1 if failures else 0)
