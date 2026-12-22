#!/usr/bin/env python3
"""http_test.py <monitor socket> <unused>: the host side of tools/ogxbox/httptest: an HTTP server on 49920 with /hello (a body
and an X-Test header), /big (64 KB), /echo (method, X-Thing and the body back), /file (1 KB) and anything else a 404.
Runs 70 s, then reports which paths the guest asked for; exits 0 if it asked for all of them."""
import http.server, threading, time, sys
FILE = bytes(range(256)) * 4
seen = set()
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, code, body, extra=()):
        self.send_response(code); self.send_header("Content-Length", str(len(body)))
        for k, v in extra: self.send_header(k, v)
        self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        seen.add(self.path)
        if self.path == "/hello": self.send(200, b"hello", [("X-Test", "yes")])
        elif self.path == "/big": self.send(200, b"x" * 65536)
        elif self.path == "/file": self.send(200, FILE)
        else: self.send(404, b"no")
    def do_POST(self):
        seen.add(self.path)
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode()
        self.send(200, f"POST {self.headers.get('X-Thing')} {body}".encode())
srv = http.server.ThreadingHTTPServer(("0.0.0.0", 49920), H)
threading.Thread(target=srv.serve_forever, daemon=True).start()
time.sleep(70)
need = {"/hello", "/big", "/echo", "/file", "/missing"}
print("host side: asked for", sorted(seen))
sys.exit(0 if need <= seen else 1)
