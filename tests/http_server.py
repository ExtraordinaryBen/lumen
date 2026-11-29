#!/usr/bin/env python3
"""A local HTTP and HTTPS server for lumen.http's tests in tests/run_host.sh. It listens on 127.0.0.1, HTTP on a
free port and HTTPS on another with the certificate and key given, and writes "<http port> <https port>" to the ports
file once both listen. Runs until killed.
  http_server.py <ports file> <cert.pem> <key.pem>
Paths: /hello (a body and an X-Test header), /echo (the method, the X-Thing header and the body back), /missing
(404), /redirect (302 to /hello), /big (64 KB), /slow (answers after 5 s), /file (a small binary file)."""
import http.server
import os
import ssl
import sys
import threading
import time

BIG = b"x" * (64 * 1024)
FILE = bytes(range(256)) * 4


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
