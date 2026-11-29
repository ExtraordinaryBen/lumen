#!/usr/bin/env python3
"""Writes the header of a content package for tests/run_host.sh: a LIVE header with the metadata Lumen reads (content
type, title ID, media ID, version, discs, display name, thumbnails) at the places the console's packages have them,
and nothing after it. Not a package the console could open.
  make_stfs.py <out> <title id hex> <name> [--type god|arcade|xbox|save] [--disc 1/2] [--icon] [--magic CON|LIVE|PIRS]
--icon puts a PNG in the title thumbnail: 8x8 of cyan, which nothing else on Lumen's screen is."""
import argparse
import struct
import zlib

TYPES = {"god": 0x00007000, "arcade": 0x000D0000, "xbox": 0x00005000, "save": 0x00000001}
HEADER_BYTES = 0xB000


def png(width, height, rgb):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = (b"\0" + bytes(rgb) * width) * height
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def text(name):
    return name.encode("utf-16-be")[:0x80].ljust(0x80, b"\0")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("out")
    parser.add_argument("title_id")
    parser.add_argument("name")
    parser.add_argument("--type", default="god", choices=TYPES)
    parser.add_argument("--disc", default="1/1")
    parser.add_argument("--icon", action="store_true")
    parser.add_argument("--magic", default="LIVE", choices=["CON", "LIVE", "PIRS"])
    args = parser.parse_args()
    disc, discs = (int(part) for part in args.disc.split("/"))
    h = bytearray(HEADER_BYTES)
    h[0:4] = args.magic.ljust(4).encode()
    struct.pack_into(">I", h, 0x340, 0xAD0E)
    struct.pack_into(">II", h, 0x344, TYPES[args.type], 2)
    struct.pack_into(">III", h, 0x354, 0x1234ABCD, 0, 0)
    struct.pack_into(">I", h, 0x360, int(args.title_id, 16))
    h[0x366], h[0x367] = disc, discs
    h[0x411:0x491] = text(args.name)
    h[0x1691:0x1711] = text(args.name)
    # A size for each thumbnail even without one, as packages made from discs have.
    struct.pack_into(">II", h, 0x1712, 0x3841, 0x3841)
    if args.icon:
        icon = png(8, 8, (0, 255, 255))
        struct.pack_into(">I", h, 0x1716, len(icon))
        h[0x571A:0x571A + len(icon)] = icon
    with open(args.out, "wb") as out:
        out.write(h)


if __name__ == "__main__":
    main()
