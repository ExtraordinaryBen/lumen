#!/usr/bin/env python3
"""make_xbe.py <out.xbe> <title> <title_id_hex> <argb|dxt1|dxt5|rgb565|bmp|none>

Writes a minimal XBE: a valid header and certificate (title name, title ID) and, unless the format is "none", a
"$$XTIMAGE" section holding a 128x128 XPR0 title image in the given format. It can't run; it exists so the scanner and
the XPR decoder can be tested, and so a PC (or an emulator's disk) can have a library of titles to list.
The image is a gradient whose colours depend on the title ID: pixel (x, y) is (x*2 + k, y*2, k, 255), k = id & 255.
MIT licensed.
"""
import struct
import sys

W = H = 128


def pixel(x, y, k):
    return ((x * 2 + k) & 255, (y * 2) & 255, k & 255, 255)


def morton(x, y, bits):
    out = 0
    for i in range(bits):
        out |= ((x >> i) & 1) << (2 * i)
        out |= ((y >> i) & 1) << (2 * i + 1)
    return out


def encode_argb(k):
    data = bytearray(W * H * 4)
    for y in range(H):
        for x in range(W):
            r, g, b, a = pixel(x, y, k)
            i = morton(x, y, 7) * 4
            data[i:i + 4] = bytes((b, g, r, a))
    return bytes(data), 0x06


def encode_rgb565(k):
    data = bytearray(W * H * 2)
    for y in range(H):
        for x in range(W):
            r, g, b, _ = pixel(x, y, k)
            i = morton(x, y, 7) * 2
            data[i:i + 2] = struct.pack("<H", (r >> 3) << 11 | (g >> 2) << 5 | b >> 3)
    return bytes(data), 0x05


def pack565(c):
    return (c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3


def encode_dxt(k, kind):
    out = bytearray()
    for by in range(H // 4):
        for bx in range(W // 4):
            px = [pixel(bx * 4 + i, by * 4 + j, k) for j in range(4) for i in range(4)]
            lo = min(px, key=lambda c: c[0] + c[1] + c[2])
            hi = max(px, key=lambda c: c[0] + c[1] + c[2])
            c0, c1 = pack565(hi), pack565(lo)
            if c0 < c1:
                c0, c1 = c1, c0
            if c0 == c1:
                c0 = min(c0 + 1, 0xFFFF)
            idx = 0
            pal = []
            def unpack(c):
                return (((c >> 11) << 3), (((c >> 5) & 63) << 2), ((c & 31) << 3))
            e0, e1 = unpack(c0), unpack(c1)
            pal = [e0, e1, tuple((2 * a + b) // 3 for a, b in zip(e0, e1)), tuple((a + 2 * b) // 3 for a, b in zip(e0, e1))]
            for i, c in enumerate(px):
                best = min(range(4), key=lambda n: sum((c[m] - pal[n][m]) ** 2 for m in range(3)))
                idx |= best << (2 * i)
            colour = struct.pack("<HHI", c0, c1, idx)
            if kind == "dxt1":
                out += colour
            else:  # DXT5 with an opaque alpha block: a0 = 255, a1 = 255, all indices 0
                out += bytes((255, 255, 0, 0, 0, 0, 0, 0)) + colour
    return bytes(out), 0x0C if kind == "dxt1" else 0x0F


def encode_bmp(k):
    row = bytearray()
    rows = []
    for y in range(H - 1, -1, -1):  # bottom-up
        r = bytearray()
        for x in range(W):
            pr, pg, pb, _ = pixel(x, y, k)
            r += bytes((pb, pg, pr))
        rows.append(bytes(r))
    pixels = b"".join(rows)
    return b"BM" + struct.pack("<IHHI", 54 + len(pixels), 0, 0, 54) + struct.pack("<IiiHHIIiiII", 40, W, H, 1, 24, 0, len(pixels), 2835, 2835, 0, 0) + pixels


def xpr(data, fmt):
    format_word = 0x00000002 | fmt << 8 | 7 << 20 | 7 << 24 | 1 << 4  # Format dword: type 2 (texture), size bits 7 and 7
    # 'XPR0', total size (patched below), offset of the pixel data; then the D3D resource: Common, Data, Lock, Format, Size.
    header = b"XPR0" + struct.pack("<II", 0, 0x800)
    header += struct.pack("<IIIII", 1, 0, 0, format_word, 0)
    header = header.ljust(0x800, b"\xff")
    body = header + data
    body = body[:4] + struct.pack("<I", len(body)) + body[8:]
    return body


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    out, title, tid_text, fmt = sys.argv[1:]
    tid = int(tid_text, 16)
    k = tid & 255
    image = None
    if fmt == "argb": image = xpr(*encode_argb(k))
    elif fmt == "rgb565": image = xpr(*encode_rgb565(k))
    elif fmt in ("dxt1", "dxt5"): image = xpr(*encode_dxt(k, fmt))
    elif fmt == "bmp": image = encode_bmp(k)
    elif fmt != "none": sys.exit("unknown format " + fmt)

    base, headers = 0x10000, 0x1000
    cert_at, sections_at, name_at = 0x178, 0x400, 0x500
    image_at = headers
    total = headers + (len(image) if image else 0)
    xbe = bytearray(total)
    xbe[0:4] = b"XBEH"
    struct.pack_into("<IIIII", xbe, 0x104, base, headers, total, 0x178, 0)
    struct.pack_into("<I", xbe, 0x118, base + cert_at)
    struct.pack_into("<II", xbe, 0x11C, 1 if image else 0, base + sections_at)
    # Certificate: size, time, title ID, 40 UTF-16 units of name, ..., allowed media, region.
    struct.pack_into("<III", xbe, cert_at, 0x1D0, 0, tid)
    name = title.encode("utf-16-le")[:78]
    xbe[cert_at + 0x0C:cert_at + 0x0C + len(name)] = name
    struct.pack_into("<I", xbe, cert_at + 0x9C, 0x00000001)
    struct.pack_into("<I", xbe, cert_at + 0xA0, 0x00000007)
    if image:
        struct.pack_into("<IIIIII", xbe, sections_at, 0, base + image_at, len(image), image_at, len(image), base + name_at)
        xbe[name_at:name_at + 10] = b"$$XTIMAGE\0"
        xbe[image_at:image_at + len(image)] = image
    open(out, "wb").write(xbe)


if __name__ == "__main__":
    main()
