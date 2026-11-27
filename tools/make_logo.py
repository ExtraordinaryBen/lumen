#!/usr/bin/env python3
"""Writes trial/images/logo.png, Lumen's placeholder mark: a teal disc with a soft edge and a light centre, 80x80 RGBA.
Only the standard library, so the image can be remade anywhere: python3 tools/make_logo.py trial/images/logo.png"""
import math
import struct
import sys
import zlib

SIZE = 80


def pixel(x, y):
    dx = x + 0.5 - SIZE / 2
    dy = y + 0.5 - SIZE / 2
    r = math.hypot(dx, dy)
    # Coverage of the disc, antialiased over a pixel; the centre fades from near white to the accent.
    alpha = max(0.0, min(1.0, SIZE / 2 - 2 - r + 0.5))
    t = min(1.0, r / (SIZE / 2 - 2))
    teal = (0x4F, 0xC3, 0xB0)
    light = (0xEA, 0xFF, 0xFA)
    k = t * t
    rgb = [round(light[i] * (1 - k) + teal[i] * k) for i in range(3)]
    return bytes(rgb + [round(alpha * 255)])


def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def main():
    rows = b"".join(b"\0" + b"".join(pixel(x, y) for x in range(SIZE)) for y in range(SIZE))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
    with open(sys.argv[1], "wb") as f:
        f.write(png)


main()
