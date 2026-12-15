#!/usr/bin/env python3
"""Makes the pictures the photo viewer's tests look at (docs/PHOTOS.md), in the folder it's given:

  o1.jpg to o8.jpg: one picture, four colours (red top left, green top right, blue bottom left, yellow bottom right), stored
                    as each of EXIF's eight orientations so that, turned upright as the tag says, each is that picture;
  big.jpg           6000 by 4000, 24 megapixels, the same four colours;
  huge.jpg          8000 by 6000, 48 megapixels: over what the viewer takes;
  thumb.jpg         800 by 600, with a 80 by 60 preview of the same four colours in its EXIF, as cameras write one;
  pic.webp, pic.gif the same four colours as a WebP (800 by 600) and a GIF (400 by 300);
  anim.gif, anim.png, anim.webp  400 by 300, three frames of 480 ms (an animated GIF, an APNG and a lossless WebP, written as Pillow packs them, as
                    changes to the last frame): red; then red with a green square (100,100 to 150,150); then all blue;
  s1.png, s2.png, s3.png  all red, all green (800 by 600) and all blue (300 by 600), for the slideshow;
  empty.jpg         a file with nothing in it; broken.jpg a JPEG's start and then nothing; text.png not a picture.
Needs Pillow. Prints "ok" when each o<n>.jpg, turned by Pillow as its tag says, is the base picture."""
import io
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageOps

folder = sys.argv[1]
os.makedirs(folder, exist_ok=True)
COLOURS = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]


def quad(width, height):
    image = Image.new("RGB", (width, height))
    draw = ImageDraw.Draw(image)
    draw.rectangle([0, 0, width // 2 - 1, height // 2 - 1], fill=COLOURS[0])
    draw.rectangle([width // 2, 0, width - 1, height // 2 - 1], fill=COLOURS[1])
    draw.rectangle([0, height // 2, width // 2 - 1, height - 1], fill=COLOURS[2])
    draw.rectangle([width // 2, height // 2, width - 1, height - 1], fill=COLOURS[3])
    return image


T = Image.Transpose
# What each orientation does to a stored picture to make it upright, and what undoes it.
UNDO = {1: None, 2: T.FLIP_LEFT_RIGHT, 3: T.ROTATE_180, 4: T.FLIP_TOP_BOTTOM, 5: T.TRANSPOSE, 6: T.ROTATE_90, 7: T.TRANSVERSE,
        8: T.ROTATE_270}
base = quad(800, 600)
good = True
for n in range(1, 9):
    stored = base.transpose(UNDO[n]) if UNDO[n] is not None else base.copy()
    exif = Image.Exif()
    exif[0x0112] = n
    exif[0x010F] = "TestCam"
    exif[0x0110] = "Model 9"
    exif[0x9003] = "2026:12:10 21:35:0%d" % (n % 10)
    path = os.path.join(folder, "o%d.jpg" % n)
    stored.save(path, quality=95, subsampling=0, exif=exif)
    turned = ImageOps.exif_transpose(Image.open(path)).convert("RGB")
    for point, colour in (((200, 150), COLOURS[0]), ((600, 150), COLOURS[1]), ((200, 450), COLOURS[2]), ((600, 450), COLOURS[3])):
        got = turned.getpixel(point)
        if max(abs(a - b) for a, b in zip(got, colour)) > 12:
            good = False
            print("o%d.jpg turned by Pillow has %s at %s, not %s" % (n, got, point, colour))
quad(6000, 4000).save(os.path.join(folder, "big.jpg"), quality=90)
quad(8000, 6000).save(os.path.join(folder, "huge.jpg"), quality=60)
# A picture with the small preview cameras put in the EXIF's second IFD (big-endian TIFF: the header, the first IFD with
# an orientation, the second with the preview's offset and length, then the preview).
small = io.BytesIO()
quad(80, 60).save(small, "JPEG", quality=90)
small = small.getvalue()
ifd0 = struct.pack(">H", 1) + struct.pack(">HHIHH", 0x0112, 3, 1, 1, 0) + struct.pack(">I", 26)
ifd1 = struct.pack(">H", 2) + struct.pack(">HHII", 0x0201, 4, 1, 56) + struct.pack(">HHII", 0x0202, 4, 1, len(small)) + struct.pack(">I", 0)
tiff = b"MM" + struct.pack(">HI", 42, 8) + ifd0 + ifd1 + small
app1 = b"\xff\xe1" + struct.pack(">H", 2 + 6 + len(tiff)) + b"Exif\0\0" + tiff
plain = io.BytesIO()
quad(800, 600).save(plain, "JPEG", quality=90)
plain = plain.getvalue()
with open(os.path.join(folder, "thumb.jpg"), "wb") as f:
    f.write(plain[:2] + app1 + plain[2:])
# The other formats, the same four colours: a lossy WebP, and a GIF (its first frame, as it's all that's shown).
quad(800, 600).save(os.path.join(folder, "pic.webp"), "WEBP", quality=90)
quad(400, 300).save(os.path.join(folder, "pic.gif"), "GIF")
frames = [Image.new("RGB", (400, 300), c) for c in ((255, 0, 0), (255, 0, 0), (0, 0, 255))]
ImageDraw.Draw(frames[1]).rectangle([100, 100, 149, 149], fill=(0, 255, 0))
frames[0].save(os.path.join(folder, "anim.gif"), save_all=True, append_images=frames[1:], duration=480, loop=0)
frames[0].save(os.path.join(folder, "anim.png"), save_all=True, append_images=frames[1:], duration=480, loop=0)
frames[0].save(os.path.join(folder, "anim.webp"), save_all=True, append_images=frames[1:], duration=480, loop=0, lossless=True)
for name in ("anim.gif", "anim.png", "anim.webp"):
    if Image.open(os.path.join(folder, name)).n_frames != 3:
        good = False
        print(name, "isn't three frames")
# The slideshow's: a red, a green and a blue picture, the whole of each.
# (the blue one narrow and tall, so the one before it shows beside it while they cross)
for n, colour, size in ((1, (255, 0, 0), (800, 600)), (2, (0, 255, 0), (800, 600)), (3, (0, 0, 255), (300, 600))):
    Image.new("RGB", size, colour).save(os.path.join(folder, "s%d.png" % n))
open(os.path.join(folder, "empty.jpg"), "wb").close()
with open(os.path.join(folder, "broken.jpg"), "wb") as f:
    f.write(open(os.path.join(folder, "o1.jpg"), "rb").read()[:300])
with open(os.path.join(folder, "text.png"), "w") as f:
    f.write("this is not a picture\n")
print("ok" if good else "WRONG")
sys.exit(0 if good else 1)
