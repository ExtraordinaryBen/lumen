#!/usr/bin/env python3
"""A homebrew catalogue for tests/homebrew/run.sh, as xenosworks' is laid out, and a server for it.
  catalogue.py make <www> <base url> <serial> <key.pem> [--v2] [--spoil package|file|signature]
  catalogue.py own <www> <base url> <list.json> [--v2]
  catalogue.py serve <www> <port file>
make writes catalogue.json, its .sig, shots/ and the packages: "alpha" (alpha.xex, by xenosworks, data in a folder),
"beta" (default.xex, by someone else) and "slow" (which the server sends slowly). --v2 is alpha's next version, without
one file and with another. own writes a list like Lumen's own: "packed" (a zip with its files in a folder, separated by
'\\'), "seven" (the same in a 7z, when there's a 7z program), "bare" (a .xex as it is; --v2 is its next version), "gone" (a link to nothing), "spoilt" (a .xex that isn't the
one listed), "late" (a .xex the server sends slowly) and an "alpha" the catalogue has too. --spoil makes the package, a file in it, or the signature not what was signed."""
import hashlib
import http.server
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib


def png():
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = (b"\0" + bytes((255, 0, 255)) * 64) * 36
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 64, 36, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def sha(data):
    return hashlib.sha256(data).hexdigest()


def make(www, base, serial, key, *options):
    v2 = "--v2" in options
    spoil = options[options.index("--spoil") + 1] if "--spoil" in options else None
    os.makedirs(os.path.join(www, "shots"), exist_ok=True)
    alpha = {"alpha.xex": b"alpha " * 1000 + (b"2" if v2 else b"1"), "data/deep/a.bin": bytes(range(256)) * 700,
             ("data/new.bin" if v2 else "old/gone.bin"): b"x" * 100}
    apps = []
    for id, author, launch, files in (("alpha", "xenosworks", "alpha.xex", alpha),
                                      ("beta", "someone", "default.xex", {"default.xex": b"beta"}),
                                      ("slow", "xenosworks", "default.xex", {"default.xex": os.urandom(400000)})):
        packed = dict(files)
        if spoil == "file" and id == "alpha":
            packed["alpha.xex"] = packed["alpha.xex"][:-1] + b"!"
        out = io.BytesIO()
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            for path, data in packed.items():
                z.writestr(path, data)
        package = out.getvalue()
        served = package[:-1] + b"!" if spoil == "package" and id == "alpha" else package
        with open(os.path.join(www, id + ".zip"), "wb") as f:
            f.write(served)
        with open(os.path.join(www, "shots", id + ".png"), "wb") as f:
            f.write(png())
        number = 2 if v2 and id == "alpha" else 1
        apps.append({"id": id, "name": id.capitalize(), "author": author, "category": "tools", "sentence": "What it is.",
                     "needs": "A thing" if id == "alpha" else "", "changes": "News.", "license": "MIT", "launch": launch,
                     "title_id": "58580001", "version": f"0.{number}", "version_number": number,
                     "screenshot": f"shots/{id}.png", "screenshot_sha256": sha(png()),
                     "package": {"url": f"{base}/{id}.zip", "size": len(package), "sha256": sha(package)},
                     "files": [{"path": p, "size": len(d), "sha256": sha(d)} for p, d in files.items()]})
    # One whose file would land outside its folder.
    apps.append(dict(apps[1], id="escape", name="Escape", files=[dict(apps[1]["files"][0], path="../default.xex")]))
    path = os.path.join(www, "catalogue.json")
    with open(path, "w") as f:
        json.dump({"format": 1, "serial": int(serial), "url": f"{base}/catalogue.json",
                   "categories": [{"id": "tools", "name": "Tools", "sentence": "Things."}], "apps": apps}, f)
    subprocess.run(["openssl", "dgst", "-sha256", "-sign", key, "-out", path + ".sig", path], check=True)
    if spoil == "signature":
        with open(path, "a") as f:
            f.write(" ")


def own(www, base, path, *options):
    number = 2 if "--v2" in options else 1
    apps = []

    def add(id, category, launch, package, files, served=None, **more):
        name = f"{id}-own.bin"
        if served is not False:
            with open(os.path.join(www, name), "wb") as f:
                f.write(served or package)
        apps.append({"id": id, "name": id.capitalize(), "author": "someone", "category": category, "sentence": "Ours.",
                     "needs": "A disc", "license": "MIT", "launch": launch, "version": "0.1", "version_number": 1,
                     "package": {"url": f"{base}/{name}", "size": len(package), "sha256": sha(package)}, "files": files} |
                    more)

    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("Top\\app.xex", b"packed")
        z.writestr("Top\\data\\a.bin", b"data")
        z.writestr("readme.txt", b"not listed")
    add("packed", "tools", "app.xex", out.getvalue(),
        [{"path": p, "from": "Top\\" + p.replace("/", "\\"), "size": len(d), "sha256": sha(d)}
         for p, d in (("app.xex", b"packed"), ("data/a.bin", b"data"))])
    if shutil.which("7z"):
        files = {"app.xex": b"seven", "data/a.bin": b"data" * 9000}
        with tempfile.TemporaryDirectory() as folder:
            os.makedirs(os.path.join(folder, "Top", "data"))
            for p, d in files.items():
                with open(os.path.join(folder, "Top", p), "wb") as f:
                    f.write(d)
            subprocess.run(["7z", "a", "seven.7z", "Top"], cwd=folder, check=True, stdout=subprocess.DEVNULL)
            with open(os.path.join(folder, "seven.7z"), "rb") as f:
                add("seven", "tools", "app.xex", f.read(),
                    [{"path": p, "from": "Top/" + p, "size": len(d), "sha256": sha(d)} for p, d in files.items()])
    for id, data, served in (("bare", b"bare %d" % number, None), ("gone", b"gone", False), ("spoilt", b"good", b"evil"),
                             ("late", os.urandom(400000), None)):
        add(id, "games", id + ".xex", data, [{"path": id + ".xex", "size": len(data), "sha256": sha(data)}], served)
        apps[-1]["package"]["bare"] = True
        if id == "gone":
            del apps[-1]["sentence"]
        if id == "bare":
            apps[-1] |= {"version": f"0.{number}", "version_number": number}
    apps.append(dict(apps[1], id="alpha", name="Our Alpha"))
    with open(path, "w") as f:
        json.dump({"format": 1, "serial": number, "url": "own", "apps": apps,
                   "categories": [{"id": "games", "name": "Games"}, {"id": "tools", "name": "Tools"}]}, f)


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        # Screenshots take a while, and are counted.
        if self.path.startswith("/shots/"):
            with open(os.path.join(self.directory, "shots.log"), "a") as f:
                f.write(self.path + "\n")
            time.sleep(0.6)
        super().do_GET()

    def copyfile(self, source, out):
        if not self.path.endswith(("slow.zip", "late-own.bin")):
            return super().copyfile(source, out)
        while data := source.read(4000):
            out.write(data)
            time.sleep(0.05)


class Server(http.server.ThreadingHTTPServer):
    # Downloads the tests cancel aren't errors.
    def handle_error(self, request, client_address):
        pass


if sys.argv[1] == "make":
    make(*sys.argv[2:])
elif sys.argv[1] == "own":
    own(*sys.argv[2:])
else:
    server = Server(("127.0.0.1", 0), lambda *a: Handler(*a, directory=sys.argv[2]))
    with open(sys.argv[3] + ".tmp", "w") as f:
        f.write(f"{server.server_address[1]}\n")
    os.replace(sys.argv[3] + ".tmp", sys.argv[3])
    server.serve_forever()
