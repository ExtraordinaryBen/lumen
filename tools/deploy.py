#!/usr/bin/env python3
"""Sends a build to a console over the network and starts it, rather than on a USB drive: every file of the console
build's dist/Lumen (lumen.xex last), to Lumen's development server (src/core/lm_dev.h), which runs while dev.txt is
beside lumen.xex, holding the token this takes; then Lumen starts again, as the new build. The console's lumen.ini,
lumen.db, covers.db and covers aren't in dist/Lumen, so they're left as they are.

  python3 tools/deploy.py 192.168.1.184 --token <dev.txt's token>

LUMEN_CONSOLE and LUMEN_TOKEN can give the address and the token instead."""

import argparse
import http.client
import os
import pathlib
import sys
import time
import urllib.parse

DEFAULT_PORT = 7372


def request(args, method, path, body=None):
    connection = http.client.HTTPConnection(args.console, args.port, timeout=60)
    target = "/" + urllib.parse.quote(path.lstrip("/")) + "?token=" + urllib.parse.quote(args.token)
    connection.request(method, target, body=body, headers={"Content-Length": str(len(body or b""))})
    response = connection.getresponse()
    text = response.read().decode("utf-8", "replace").strip()
    connection.close()
    return response.status, text


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("console", nargs="?", default=os.environ.get("LUMEN_CONSOLE"), help="the console's address")
    parser.add_argument("--token", default=os.environ.get("LUMEN_TOKEN"), help="the token in the console's dev.txt")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"dev.txt's port, {DEFAULT_PORT} unless given")
    parser.add_argument("--dist", type=pathlib.Path, default=pathlib.Path("build/xbox/dist/Lumen"),
                        help="the build's folder, build/xbox/dist/Lumen by default")
    parser.add_argument("--no-restart", action="store_true", help="send the files, but don't start Lumen again")
    args = parser.parse_args()
    if not args.console or not args.token:
        parser.error("the console's address and dev.txt's token are needed (or LUMEN_CONSOLE and LUMEN_TOKEN)")
    if not (args.dist / "lumen.xex").is_file():
        parser.error(f"{args.dist} has no lumen.xex: build for the console first")

    try:
        status, text = request(args, "GET", "/")
    except OSError as error:
        sys.exit(f"deploy: can't reach {args.console}:{args.port} ({error}). Is Lumen running, with dev.txt beside it?")
    if status != 200:
        sys.exit(f"deploy: {args.console} said {status}: {text}")
    print(f"deploy: {args.console} runs {text}")

    files = sorted(p for p in args.dist.rglob("*") if p.is_file())
    files.sort(key=lambda p: p.name == "lumen.xex")
    start = time.monotonic()
    sent = 0
    for path in files:
        rel = path.relative_to(args.dist).as_posix()
        data = path.read_bytes()
        status, text = request(args, "PUT", rel, data)
        if status != 200:
            sys.exit(f"deploy: {rel}: {status} {text}")
        sent += len(data)
        print(f"deploy: {rel} ({len(data)} bytes)")
    seconds = time.monotonic() - start
    print(f"deploy: {len(files)} files, {sent / 1048576:.1f} MB in {seconds:.1f} s")
    if args.no_restart:
        return
    status, text = request(args, "POST", "/restart")
    if status != 200:
        sys.exit(f"deploy: the restart: {status} {text}")
    print("deploy: Lumen is starting again as the new build")


if __name__ == "__main__":
    main()
