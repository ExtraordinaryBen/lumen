#!/usr/bin/env python3
"""hdd-get.py <hdd.qcow2> <out_dir> [--drive c|e] [--dir /sub/folder] [name ...]

Copies files from a drive's folder (default C:\\) of an xemu HDD image into out_dir (default: every file except .xbe).
Requires pyfatx and qemu-img. MIT licensed.
"""
import os
import re
import subprocess
import sys
import tempfile

from pyfatx import Fatx


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    qcow, out_dir, rest = sys.argv[1], sys.argv[2], sys.argv[3:]
    drive, folder, names = "c", "", []
    while rest:
        arg = rest.pop(0)
        if arg == "--drive":
            drive = rest.pop(0)
        elif arg == "--dir":
            folder = rest.pop(0).rstrip("/")
        else:
            names.append(arg)
    os.makedirs(out_dir, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=os.path.abspath(out_dir)) as tmp:
        raw = os.path.join(tmp, "hdd.img")
        subprocess.run(["qemu-img", "convert", "-f", "qcow2", "-O", "raw", qcow, raw], check=True)
        fs = Fatx(raw, drive=drive)
        if not names:
            names = [re.search(r"name=(\S+)", repr(e)).group(1) for e in fs.listdir(folder + "/")]
            names = [n for n in names if not n.lower().endswith(".xbe")]
        for n in names:
            if fs.get_attr(folder + "/" + n).is_directory:
                continue
            try:
                data = bytes(fs.read(folder + "/" + n))
            except AssertionError:
                print("cannot read %s:%s/%s" % (drive.upper(), folder, n), file=sys.stderr)
                continue
            with open(os.path.join(out_dir, n), "wb") as f:
                f.write(data)
            print("%s:%s/%s -> %s (%d bytes)" % (drive.upper(), folder, n, os.path.join(out_dir, n), len(data)))


if __name__ == "__main__":
    main()
