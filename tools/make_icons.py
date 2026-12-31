#!/usr/bin/env python3
"""Draws the icons Files' rows have, ui/images/icons/<name>.png: white on nothing, for the stylesheet to colour
(image-color). Original artwork. 32x32, as the original Xbox's GPU wants textures' sides powers of two. Needs Pillow.

  python3 tools/make_icons.py"""

import pathlib

from PIL import Image, ImageDraw

OUT = pathlib.Path(__file__).resolve().parent.parent / "ui" / "images" / "icons"
SIZE, SCALE = 32, 16
ON, OFF = 255, 0


class Pen:
    """A mask drawn SCALE times as large, in the icon's own pixels."""

    def __init__(self):
        self.mask = Image.new("L", (SIZE * SCALE, SIZE * SCALE), OFF)
        self.draw = ImageDraw.Draw(self.mask)

    def box(self, x0, y0, x1, y1, radius=0, fill=ON):
        self.draw.rounded_rectangle([x0 * SCALE, y0 * SCALE, x1 * SCALE - 1, y1 * SCALE - 1], radius * SCALE, fill=fill)

    def disc(self, x, y, r, fill=ON):
        self.draw.ellipse([(x - r) * SCALE, (y - r) * SCALE, (x + r) * SCALE - 1, (y + r) * SCALE - 1], fill=fill)

    def shape(self, points, fill=ON):
        self.draw.polygon([(x * SCALE, y * SCALE) for x, y in points], fill=fill)

    def line(self, points, width, fill=ON):
        self.draw.line([(x * SCALE, y * SCALE) for x, y in points], fill=fill, width=int(width * SCALE), joint="curve")
        for x, y in points:
            self.disc(x, y, width / 2, fill)

    def sheet(self):
        """A page with its corner folded."""
        self.box(6, 2, 26, 30, 3)
        self.shape([(18, 0), (32, 0), (32, 11), (27, 11)], OFF)
        self.shape([(19, 3), (19, 10), (26, 10)])


def drive(p):
    p.box(2, 8, 30, 24, 4)
    p.box(6, 14.5, 17, 17.5, 1.5, OFF)
    p.disc(24, 16, 2.4, OFF)


def folder(p):
    p.box(2, 5, 15, 14, 3)
    p.box(2, 8, 30, 27, 3)


def file(p):
    p.sheet()


def text(p):
    p.sheet()
    for y, x1 in ((14, 22), (18.5, 22), (23, 17)):
        p.box(10, y, x1, y + 2, 1, OFF)


def image(p):
    p.box(2, 5, 30, 27, 3)
    p.disc(9.5, 11.5, 2.6, OFF)
    p.shape([(5, 24), (12, 16), (16, 20), (21.5, 12.5), (27, 20), (27, 24)], OFF)


def music(p):
    p.disc(9, 24, 4.6)
    p.disc(23, 21, 4.6)
    p.box(11, 6, 13.6, 24)
    p.box(25, 3, 27.6, 21)
    p.shape([(11, 6), (27.6, 2.5), (27.6, 9), (11, 12.5)])


def program(p):
    p.disc(16, 16, 14)
    p.shape([(12, 8.5), (24.5, 16), (12, 23.5)], OFF)


def archive(p):
    p.box(3, 4, 29, 11, 2)
    p.box(5, 13, 27, 28, 2)
    p.box(12, 16.5, 20, 19.5, 1.5, OFF)


def mark(p):
    p.box(3, 3, 29, 29, 6)
    p.line([(9.5, 16.5), (14, 21), (22.5, 11.5)], 3.4, OFF)


OUT.mkdir(parents=True, exist_ok=True)
for draw in (drive, folder, file, text, image, music, program, archive, mark):
    pen = Pen()
    draw(pen)
    icon = Image.new("RGBA", (SIZE, SIZE), (255, 255, 255, 0))
    icon.putalpha(pen.mask.resize((SIZE, SIZE), Image.LANCZOS))
    icon.save(OUT / f"{draw.__name__}.png", optimize=True)
