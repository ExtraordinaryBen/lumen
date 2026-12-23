#!/usr/bin/env python3
"""A local HTTP and HTTPS server for lumen.http's tests in tests/run_host.sh. It listens on 127.0.0.1, HTTP on a
free port and HTTPS on another with the certificate and key given, and writes "<http port> <https port>" to the ports
file once both listen. Runs until killed.
  http_server.py <ports file> <cert.pem> <key.pem>
Paths: /hello (a body and an X-Test header), /echo (the method, the X-Thing header and the body back), /missing
(404), /redirect (302 to /hello), /big (64 KB), /slow (answers after 5 s), /file (a small binary file); /dump/, laid
out as the archive of XboxUnity's covers is, for plugins/covers: 58410001 has two covers, the official one 76 a PNG;
4C410099 has none; 584111F0's one cover isn't an image; 415607E1's listing names it "Locked Away"; any other title
isn't there. /pack/, laid out as the cover pack on GitHub is: 4C410099 among the original Xbox games, 584111F0 and
58410001 among the 360's. /mb/ws/2/discid/<disc ID>, as MusicBrainz answers for a disc, for plugins/cdinfo: any disc is "Test Album"
by "Test Band & Friends", two tracks, its release with no cover of its own but its release group's, at
/caa/release-group/rg-1/front-500, a redirect to a green PNG; /mb/agent, the User-Agent the last lookup came with."""
import http.server
import json
import os
import ssl
import sys
import threading
import time
import struct
import zlib

BIG = b"x" * (64 * 1024)
FILE = bytes(range(256)) * 4


def png(width, height, rgb):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = (b"\0" + bytes(rgb) * width) * height
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def listing(title_id, covers, name=""):
    return ("[" + ",".join(
        f'{{"titleid":"{title_id}","name":"{name}","official":{official},"rating":{rating},'
        f'"url":"http:\\/\\/XboxUnity.net\\/api\\/boxart\\/{cover}","uploaddate":"{date}"}}'
        for cover, official, rating, date in covers) + "]").encode()


def disc_lookup(disc_id):
    return json.dumps({"id": disc_id, "releases": [{
        "id": "rel-1", "title": "Test Album", "date": "2001-05-06",
        "artist-credit": [{"name": "Test Band", "joinphrase": " & "}, {"name": "Friends", "joinphrase": ""}],
        "cover-art-archive": {"front": False}, "release-group": {"id": "rg-1"},
        "media": [{"discs": [{"id": disc_id}], "track-count": 2, "tracks": [
            {"position": 1, "title": "First Song"}, {"position": 2, "title": "Second Song"}]}]}]}).encode()


last_agent = ["none"]


DUMP = {
    "/dump/58410001.json": listing("58410001", [(9, "false", '"5"', "2020-01-01 00:00:00"),
                                                (76, "true", "null", "2011-02-20 00:00:00")]),
    "/dump/58410001/76/front.png": png(5, 7, (200, 30, 30)),
    "/dump/58410001/9/front.png": png(5, 7, (30, 30, 200)),
    "/dump/4C410099.json": b"[]",
    "/dump/584111F0.json": listing("584111F0", [(5, "true", '"4"', "2015-01-01 00:00:00")]),
    "/dump/584111F0/5/front.png": b"<html>not an image</html>",
    "/dump/415607E1.json": listing("415607E1", [(3, "true", '"5"', "2012-01-01 00:00:00")], "Locked Away"),
    "/dump/415607E1/3/front.png": png(5, 7, (30, 200, 30)),
    "/pack/xdb/4C410099.jpg": png(5, 7, (30, 30, 200)),
    "/pack/x360/5841/584111F0.jpg": png(5, 7, (30, 30, 200)),
    "/pack/x360/5841/58410001.jpg": png(5, 7, (30, 30, 200)),
    "/caa/img/rg-1.png": png(5, 5, (0, 200, 0)),
}


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def send(self, status, body, headers=()):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def answer(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else b""
        if self.path == "/hello":
            self.send(200, b"hello", [("X-Test", "yes"), ("Content-Type", "text/plain")])
        elif self.path == "/echo":
            thing = self.headers.get("X-Thing", "")
            self.send(200, f"{self.command} {thing} ".encode() + body)
        elif self.path == "/redirect":
            self.send(302, b"", [("Location", "/hello")])
        elif self.path == "/big":
            self.send(200, BIG)
        elif self.path == "/slow":
            time.sleep(5)
            self.send(200, b"late")
        elif self.path == "/file":
            self.send(200, FILE, [("Content-Type", "application/octet-stream")])
        elif self.path.startswith("/mb/ws/2/discid/"):
            last_agent[0] = self.headers.get("User-Agent", "")
            self.send(200, disc_lookup(self.path.split("/")[-1].split("?")[0]), [("Content-Type", "application/json")])
        elif self.path == "/mb/agent":
            self.send(200, last_agent[0].encode())
        elif self.path == "/caa/release-group/rg-1/front-500":
            self.send(307, b"", [("Location", "/caa/img/rg-1.png")])
        elif self.path in DUMP:
            self.send(200, DUMP[self.path])
        else:
            self.send(404, b"nope")

    do_GET = do_POST = do_PUT = do_HEAD = answer


class Server(http.server.ThreadingHTTPServer):
    # Clients the tests cut off on purpose (timeouts, refused certificates) aren't errors.
    def handle_error(self, request, client_address):
        pass


def main():
    ports_file, cert, key = sys.argv[1:4]
    plain = Server(("127.0.0.1", 0), Handler)
    secure = Server(("127.0.0.1", 0), Handler)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    secure.socket = context.wrap_socket(secure.socket, server_side=True)
    for server in (plain, secure):
        threading.Thread(target=server.serve_forever, daemon=True).start()
    with open(ports_file + ".tmp", "w") as out:
        out.write(f"{plain.server_address[1]} {secure.server_address[1]}\n")
    os.replace(ports_file + ".tmp", ports_file)
    threading.Event().wait()


if __name__ == "__main__":
    main()
