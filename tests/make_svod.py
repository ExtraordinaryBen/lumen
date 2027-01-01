#!/usr/bin/env python3
"""make_svod.py <package> <title ID> <name> <folder>: an original Xbox content package (type 00005000) holding the folder's
files on a disc, as the console keeps one: the header at <package>, and the disc's image in <package>.data/Data0000 with
tables of its blocks' hashes. For the Game Share tests; nothing is signed. The image must fit one Data file (165 MB)."""
import hashlib
import os
import struct
import sys

SECTOR, BLOCK, PER_TABLE = 2048, 4096, 0xCC
package, title_id, name, folder = sys.argv[1:5]
image = bytearray(0x10800)


def place(data):
    """data at the image's next sector, which it returns; what's left of its last sector is zeros."""
    at = len(image) // SECTOR
    image.extend(data + b"\0" * (-len(data) % SECTOR))
    return at


def directory(path):
    """The directory's sector and size, its files' data and subdirectories placed first."""
    entries = []
    for entry in sorted(os.listdir(path), key=str.upper):
        full = os.path.join(path, entry)
        if os.path.isdir(full):
            sector, size = directory(full)
            entries.append((entry.encode(), sector, size, 0x10))
        else:
            data = open(full, "rb").read()
            entries.append((entry.encode(), place(data), len(data), 0x20))
    if not entries:
        return place(b"\xff" * SECTOR), SECTOR
    # The first entry is the tree's root, so the one in the middle of the names goes first. Each is on a 4-byte boundary,
    # and none runs from one sector into the next.
    entries.insert(0, entries.pop(len(entries) // 2))
    offsets, at = [], 0
    for entry in entries:
        need = 14 + len(entry[0])
        if at // SECTOR != (at + need - 1) // SECTOR:
            at = (at // SECTOR + 1) * SECTOR
        offsets.append(at)
        at += need + (-need % 4)
    table = bytearray(b"\xff" * (at + (-at % SECTOR)))
    order = sorted(range(len(entries)), key=lambda i: entries[i][0].upper())

    def tree(low, high):
        """A balanced tree of entries low to high, and its root's offset."""
        if low >= high:
            return 0
        middle = (low + high) // 2
        label, sector, size, attributes = entries[order[middle]]
        where = offsets[order[middle]]
        before, after = tree(low, middle), tree(middle + 1, high)
        struct.pack_into("<HHIIBB", table, where, before, after, sector, size, attributes, len(label))
        table[where + 14:where + 14 + len(label)] = label
        return where // 4

    assert tree(0, len(entries)) == 0
    return place(bytes(table)), len(table)


sector, size = directory(folder)
struct.pack_into("<20sII", image, 0x10000, b"MICROSOFT*XBOX*MEDIA", sector, size)
image[0x107EC:0x10800] = b"MICROSOFT*XBOX*MEDIA"
image.extend(b"\0" * (-len(image) % BLOCK))
blocks = len(image) // BLOCK
assert blocks <= 203 * PER_TABLE, "too much for one Data file"


def sha1(data):
    return hashlib.sha1(data).digest()


tables = []
for at in range(0, blocks, PER_TABLE):
    run = [bytes(image[b * BLOCK:(b + 1) * BLOCK]) for b in range(at, min(at + PER_TABLE, blocks))]
    tables.append((b"".join(map(sha1, run)).ljust(BLOCK, b"\0"), b"".join(run)))
master = b"".join(sha1(t) for t, _ in tables).ljust(BLOCK, b"\0")
os.makedirs(package + ".data", exist_ok=True)
with open(package + ".data/Data0000", "wb") as out:
    out.write(master + b"".join(t + run for t, run in tables))

header = bytearray(0xB000)
header[0:4] = b"LIVE"
struct.pack_into(">I", header, 0x340, 0xAD0E)
struct.pack_into(">I", header, 0x344, 0x00005000)
struct.pack_into(">I", header, 0x360, int(title_id, 16))
header[0x379:0x37D] = bytes([0x24, 5, 5, 0x11])
header[0x37D:0x391] = sha1(master)
header[0x392:0x395] = blocks.to_bytes(3, "big")
struct.pack_into(">IQI", header, 0x39D, 1, os.path.getsize(package + ".data/Data0000"), 1)
title = name.encode("utf-16-be")
header[0x411:0x411 + len(title)] = title
header[0x32C:0x340] = sha1(bytes(header[0x344:]))
with open(package, "wb") as out:
    out.write(header)
