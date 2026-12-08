#!/usr/bin/env python3
"""Raw requests to Lumen's development server (src/core/lm_dev.h) for tests/run_host.sh, as a client that doesn't tidy
paths would send them: each argument "METHOD PATH [BODY]" sent as it is, and the status printed: "PUT /../x 400"."""
import socket
import sys

port, token = int(sys.argv[1]), sys.argv[2]
for spec in sys.argv[3:]:
    method, path, *rest = spec.split(" ", 2)
    body = (rest[0] if rest else "").encode()
    sock = socket.create_connection(("127.0.0.1", port), timeout=10)
    sock.sendall(f"{method} {path}?token={token} HTTP/1.1\r\nContent-Length: {len(body)}\r\n\r\n".encode() + body)
    reply = b""
    while True:
        chunk = sock.recv(4096)
        if not chunk:
            break
        reply += chunk
    sock.close()
    print(method, path, reply.split(b" ", 2)[1].decode() if b" " in reply else "none")
