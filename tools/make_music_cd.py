# python3 tools/make_music_cd.py ui/images/music-cd.png
# Draws ui/images/music-cd.png: a CD on a dark card, the picture a music CD shows as on the games' covers.
import sys
from PIL import Image, ImageDraw
W, H, S = 300, 420, 4
im = Image.new("RGB", (W * S, H * S), (23, 33, 51))
d = ImageDraw.Draw(im)
cx, cy, r = W * S // 2, int(H * S * 0.44), int(W * S * 0.40)
# The disc: a silver rim, rainbow-tinted rings, the clear centre and the hole.
for i, colour in enumerate([(200, 206, 214), (176, 196, 222), (214, 186, 222), (186, 222, 206), (222, 212, 176)]):
    rr = r - i * r // 9
    d.ellipse((cx - rr, cy - rr, cx + rr, cy + rr), fill=colour)
d.ellipse((cx - r * 0.36, cy - r * 0.36, cx + r * 0.36, cy + r * 0.36), fill=(150, 160, 175))
d.ellipse((cx - r * 0.30, cy - r * 0.30, cx + r * 0.30, cy + r * 0.30), fill=(205, 212, 222))
d.ellipse((cx - r * 0.10, cy - r * 0.10, cx + r * 0.10, cy + r * 0.10), fill=(23, 33, 51))
# A note under it.
nx, ny = cx, int(H * S * 0.84)
d.ellipse((nx - 70, ny - 10, nx + 10, ny + 50), fill=(79, 195, 176))
d.rectangle((nx - 2, ny - 170, nx + 14, ny + 20), fill=(79, 195, 176))
d.polygon([(nx + 14, ny - 170), (nx + 110, ny - 120), (nx + 110, ny - 80), (nx + 14, ny - 120)], fill=(79, 195, 176))
im.resize((W, H), Image.LANCZOS).save(sys.argv[1], optimize=True)
