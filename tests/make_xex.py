#!/usr/bin/env python3
"""Writes small XEX2 files for tests/run_host.sh: just the headers and an image holding a title's XDBF database (its
name, and an icon), laid out as xsdk's tools/elf2xex.py and the console's titles lay them out. Not runnable.
  make_xex.py <out.xex> <title id hex> <name> [--basic] [--encrypted] [--version 1.2.3.4] [--disc 1/2]
--basic stores the image with basic compression, leaving out of the file a run of zeros in the middle of the
database, which the reader must put back; --encrypted marks it encrypted, so only the IDs can be read."""
import argparse
import struct
import zlib

KEY_RESOURCE_INFO = 0x000002FF
KEY_FILE_FORMAT_INFO = 0x000003FF
KEY_IMAGE_BASE_ADDRESS = 0x00010201
KEY_EXECUTION_INFO = 0x00040006
BASE = 0x82000000


def png(width, height, rgb):
    """A PNG of one colour, to find on screen where Lumen draws the icon."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = (b"\0" + bytes(rgb) * width) * height
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


# Magenta, which nothing else on Lumen's screen is.
ICON = png(8, 8, (255, 0, 255))
ZEROS = 64


def xdbf(name):
    """The database, and where in it its run of zeros starts: an entry of ZEROS zero bytes, between the strings and
    the icon, as a title's database has runs of zeros in its images."""
    text = name.encode()
    strings = struct.pack(">HH", 0x8000, len(text)) + text
    xstr = struct.pack(">4sIIH", b"XSTR", 1, 2 + len(strings), 1) + strings
    xstc = struct.pack(">4sIII", b"XSTC", 1, 4, 1)
    contents = [(1, 0x58535443, xstc), (3, 1, xstr), (9, 1, bytes(ZEROS)), (2, 0x8000, ICON)]
    entries, data = b"", b""
    zeros_at = 0
    for section, entry_id, content in contents:
        if section == 9:
            zeros_at = len(data)
        entries += struct.pack(">HQII", section, entry_id, len(data), len(content))
        data += content
    free = struct.pack(">II", len(data), 0xFFFFFFFF - len(data))
    head = struct.pack(">4sIIIII", b"XDBF", 0x10000, len(contents), len(contents), 1, 1) + entries + free
    return head + data, len(head) + zeros_at


def version(text):
    major, minor, build, qfe = (int(part) for part in text.split("."))
    return major << 28 | minor << 24 | build << 8 | qfe


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("out")
    parser.add_argument("title_id")
    parser.add_argument("name")
    parser.add_argument("--basic", action="store_true")
    parser.add_argument("--encrypted", action="store_true")
    parser.add_argument("--version", default="1.0.0.0")
    parser.add_argument("--disc", default="1/1")
    args = parser.parse_args()
    title_id = int(args.title_id, 16)
    disc, discs = (int(part) for part in args.disc.split("/"))

    database, zeros_at = xdbf(args.name)
    offset = 0x400
    image = bytes(offset) + database + bytes(0x200)
    resource = struct.pack(">I8sII", 20, f"{title_id:08X}".encode(), BASE + offset, len(database))
    if args.basic:
        # The file has the image up to the database's zeros, then the rest after them.
        hole = offset + zeros_at
        assert image[hole:hole + ZEROS] == bytes(ZEROS)
        blocks = [(hole, ZEROS), (len(image) - hole - ZEROS, 0)]
        data = image[:hole] + image[hole + ZEROS:]
        compression = 1
    else:
        blocks = []
        data = image
        compression = 0
    format_info = struct.pack(">IHH", 8 + 8 * len(blocks), 1 if args.encrypted else 0, compression)
    format_info += b"".join(struct.pack(">II", *block) for block in blocks)
    execution = struct.pack(">IIIIBBBBI", 0x12345678, version(args.version), 0, title_id, 0, 0, disc, discs, 0)

    blocks_data = {KEY_RESOURCE_INFO: resource, KEY_FILE_FORMAT_INFO: format_info, KEY_EXECUTION_INFO: execution}
    keys = sorted(list(blocks_data) + [KEY_IMAGE_BASE_ADDRESS])
    table_end = 0x18 + 8 * len(keys)
    security = (table_end + 7) & ~7
    data_start = security + 0x180
    table, header_data = b"", b""
    for key in keys:
        if key == KEY_IMAGE_BASE_ADDRESS:
            table += struct.pack(">II", key, BASE)
            continue
        table += struct.pack(">II", key, data_start + len(header_data))
        block = blocks_data[key]
        header_data += block + bytes(-len(block) % 8)
    header_size = (data_start + len(header_data) + 0xFFF) & ~0xFFF
    header = bytearray(header_size)
    struct.pack_into(">4sIIIII", header, 0, b"XEX2", 1, header_size, 0, security, len(keys))
    header[0x18:0x18 + len(table)] = table
    struct.pack_into(">I", header, security + 0x110, BASE)
    header[data_start:data_start + len(header_data)] = header_data
    with open(args.out, "wb") as out:
        out.write(bytes(header) + data)


main()
