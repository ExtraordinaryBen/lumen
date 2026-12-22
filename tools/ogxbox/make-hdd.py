#!/usr/bin/env python3
"""make-hdd.py <out.qcow2> <default.xbe> [asset ...] [--e <dir>:<name> ...]

Builds an xemu hard-disk image with DukeDash installed as the dashboard:
C:\\xboxdash.xbe plus the given assets next to it (nxdk maps D: to the XBE's folder).
--e copies a folder to E:\\<name>\\... (the games). An asset is a file (copied to C:\\<name>) or a folder written as <dir>:<name> (copied to C:\\<name>\\...).
Requires pyfatx and qemu-img. MIT licensed.
"""
import os
import subprocess
import sys
import tempfile

from pyfatx import Fatx


def make_dirs(fs, path):
    """mkdir -p: this pyfatx's mkdir has no recursive option."""
    built = ""
    for part in [p for p in path.split("/") if p]:
        built += "/" + part
        try:
            fs.get_attr(built)
        except AssertionError:
            fs.mkdir(built)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    out, xbe, rest = sys.argv[1], sys.argv[2], sys.argv[3:]
    assets, e_specs = [], []
    while rest:
        arg = rest.pop(0)
        if arg == "--e":
            e_specs.append(rest.pop(0))
        else:
            assets.append(arg)
    # The raw image is a real 8 GiB file; /tmp is often a smaller tmpfs, so build beside the output.
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(out))) as tmp:
        raw = os.path.join(tmp, "hdd.img")
        Fatx.create(raw)
        fs = Fatx(raw, drive="c")
        # E: holds the games. Written before C:, whose multi-MB XBE must come last (see below).
        e_files = []
        efs = Fatx(raw, drive="e")
        for spec in e_specs:
            folder, dest = spec.rsplit(":", 1)
            for root, _, names in sorted(os.walk(folder)):
                for n in sorted(names):
                    src = os.path.join(root, n)
                    e_files.append(("/" + dest + "/" + os.path.relpath(src, folder).replace(os.sep, "/"), src))
        for dst, src in e_files:
            make_dirs(efs, os.path.dirname(dst))
            with open(src, "rb") as f:
                efs.write(dst, f.read())
        # Order matters: with pyfatx/libfatx, files written AFTER a multi-MB file came out
        # empty or unreadable (breaking the dashboard with Xbox error 13). Write the XBE last.
        files = []
        for a in assets:
            if ":" in a and os.path.isdir(a.rsplit(":", 1)[0]):
                folder, dest = a.rsplit(":", 1)
                for root, _, names in sorted(os.walk(folder)):
                    for n in sorted(names):
                        src = os.path.join(root, n)
                        files.append(("/" + dest + "/" + os.path.relpath(src, folder).replace(os.sep, "/"), src))
            else:
                files.append(("/" + os.path.basename(a), a))
        files.append(("/xboxdash.xbe", xbe))
        for dst, src in files:
            make_dirs(fs, os.path.dirname(dst))
            with open(src, "rb") as f:
                fs.write(dst, f.read())
        # Verify from a fresh handle, so a corrupt image fails here instead of on the console.
        fs = Fatx(raw, drive="c")
        for dst, src in files:
            with open(src, "rb") as f:
                want = f.read()
            got = bytes(fs.read(dst)) if want else b""
            if got != want:
                sys.exit("verify failed for C:" + dst.replace("/", "\\"))
            print("C:" + dst.replace("/", "\\"), len(want), "bytes OK")
        efs = Fatx(raw, drive="e")
        for dst, src in e_files:
            with open(src, "rb") as f:
                want = f.read()
            if bytes(efs.read(dst)) != want:
                sys.exit("verify failed for E:" + dst.replace("/", "\\"))
        if e_files:
            print("E:", len(e_files), "files OK")
        subprocess.run(["qemu-img", "convert", "-f", "raw", "-O", "qcow2", "-c", raw, out], check=True)
    print("wrote", out)


if __name__ == "__main__":
    main()
