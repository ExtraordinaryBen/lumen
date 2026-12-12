#!/usr/bin/env python3
"""Checks lumen_host's output (docs/PHOTOS.md): its "pixel x,y = AARRGGBB" lines, in groups of four (the top left, top
right, bottom left and bottom right of a picture), are red, green, blue and yellow, each channel within a few steps, as the
tests' pictures are. Prints "ok <groups>" or what's wrong.

  tests/photo_pixels.py <lumen_host's output> <how many groups>"""
import re
import sys

EXPECTED = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]
# The lines for pixel 1,1 only make the screen draw, so the picture is there to look at: they aren't counted.
pixels = [int(m.group(1), 16) for m in re.finditer(r"^pixel (?!1,1 )\d+,\d+ = ([0-9A-F]{8})$", open(sys.argv[1]).read(), re.M)]
groups = int(sys.argv[2])
if len(pixels) != groups * 4:
    print("wrong: %d pixels, wanted %d" % (len(pixels), groups * 4))
    sys.exit(1)
for g in range(groups):
    for i in range(4):
        value = pixels[g * 4 + i]
        got = ((value >> 16) & 255, (value >> 8) & 255, value & 255)
        if max(abs(a - b) for a, b in zip(got, EXPECTED[i])) > 14:
            print("wrong: picture %d, place %d is %s, wanted %s" % (g + 1, i, got, EXPECTED[i]))
            sys.exit(1)
print("ok %d" % groups)
