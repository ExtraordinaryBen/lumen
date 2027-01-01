#!/usr/bin/env python3
"""share.py <work folder> prepare <game id> <title> <size>: a lumen.db in the work folder with that game in Game Share's
queue, so the console starts downloading it by itself. share.py <work folder> check <game folder>: every file of the game,
on the disk image's E:\\Games, against the PC's copy, and what the game itself wrote (E:\\TDATA, E:\\UDATA). Run by
test-share.sh. Requires pyfatx and qemu-img."""
import os
import sqlite3
import subprocess
import sys
import tempfile

work, what = sys.argv[1:3]
if what == "prepare":
    ident, title, size = sys.argv[3:6]
    db = sqlite3.connect(os.path.join(work, "lumen.db"))
    db.execute("CREATE TABLE IF NOT EXISTS downloads(position INTEGER PRIMARY KEY, id BLOB NOT NULL, title TEXT NOT NULL, "
               "size INTEGER NOT NULL)")
    db.execute("INSERT INTO downloads VALUES(0, ?, ?, ?)", (bytes.fromhex(ident), title, int(size)))
    db.commit()
    sys.exit(0)

from pyfatx import Fatx

game = sys.argv[3]
with tempfile.TemporaryDirectory(dir=work) as tmp:
    raw = os.path.join(tmp, "hdd.img")
    subprocess.run(["qemu-img", "convert", "-O", "raw", os.path.join(work, "hdd.qcow2"), raw], check=True)
    fs = Fatx(raw, drive="e")

    def names(folder):
        try:
            return [(e.filename, e.is_directory) for e in fs.listdir(folder)]
        except AssertionError:
            return []

    folders = [n for n, is_dir in names("/Games") if is_dir and not n.startswith(".")]
    print("E:\\Games:", folders)
    print("E:\\TDATA:", [n for n, _ in names("/TDATA")], " E:\\UDATA:", [n for n, _ in names("/UDATA")])
    good = bad = 0
    for root, _, files in os.walk(game):
        for name in files:
            path = os.path.join(root, name)
            on_e = "/Games/" + (folders[0] if folders else "?") + "/" + os.path.relpath(path, game)
            want = open(path, "rb").read()
            try:
                same = (bytes(fs.read(on_e)) if want else b"") == want
            except AssertionError:
                same = False
            good, bad = good + same, bad + (not same)
            if not same and bad < 6:
                print("differs or missing:", on_e)
    print(("PASS" if good and not bad else "FAIL") + ": %d files the same, %d not" % (good, bad))
    sys.exit(0 if good and not bad else 1)
