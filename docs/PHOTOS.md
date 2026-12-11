# Photos: a plan (not built yet)

Status: **planned** (2026-12-11). Nothing here is written; this is the plan, and what it rests on. Nothing in it has
been measured on a console.

The aim: look at pictures on the console, from a photo folder as a gallery of thumbnails and one at a time full screen,
with a slideshow.

## What it would be

- **Menu > Photos**, a new area between Music and Game Share.
- **Photo folders**, as Music has Music folders: `hdd:\Photos`, `usb0:\Photos` and `usb1:\Photos` unless `lumen.ini` has
  `photos = <folder>` lines, and a **Photo folders** page to add and remove them (docs/UI.md, the Game folders and Music
  folders pages share their code, so this is one more kind).
- **Albums:** each folder holding images, up to three folders deep (as Music's albums), and an "All photos" view sorted by
  the date taken.
- **The gallery:** a grid of thumbnails, about 6 across and 3 rows visible, each 4:3 and cropped to fill.
- **The viewer:** full screen, fit to the screen, with a caption (name, size, date taken, camera) that fades after a few
  seconds.
- **Formats:** PNG, JPEG (progressive too), BMP and TGA, which Lumen already decodes; GIF as a still (its first frame) is
  a small addition. WebP and HEIC wouldn't be supported.
- **From Files:** A on an image opens the viewer on that folder.

## Controls

| | Gallery | Viewer |
| --- | --- | --- |
| D-pad, left stick | move through the grid | previous, next |
| LB, RB | a page of rows | previous, next |
| LT, RT | scroll by how far down, as lists do (docs/UI.md) | zoom out, in, by how far down |
| Right stick | | pan when zoomed (**new**: only the buttons, the left stick and the triggers are read today) |
| A | open | show or hide the caption |
| Y | actions: slideshow, details | actions: slideshow, rotate, details, reset the zoom |
| B | back | back |

**Slideshow:** a crossfade, with an interval of 3, 5, 10 or 30 seconds; the music keeps playing. B stops it.

## How it fits what's there

- **Decoding:** stb_image is built in already, with PNG, JPEG, TGA and BMP on (`src/ui/ui_system.cpp`), but
  `ui_decode_rgba` refuses images over 4096 pixels a side. A 6000 by 4000 camera photo is over that, so the limit would
  go up to about 32 megapixels, with a memory check, and a larger image says so. GIF is enabled by adding `STBI_ONLY_GIF`.
- **EXIF:** stb_image ignores a JPEG's orientation, so a small reader, `src/core/lm_exif.c` in the style of `lm_tags.c`,
  gives the orientation (1 to 8), the date taken, the camera and the embedded thumbnail. Plugins could get it as
  `lumen.exif(path)`, as they get `lumen.tags`.
- **Thumbnails:** the cover cache (`src/ui/ui_covers.cpp`) is already a thread with a disk cache, taking a size, a shape
  and a name prefix. A third shape, crop to fill, and a folder `cache\thumbs\` at 256 by 192 as DXT1 (about 24 KB each)
  make the gallery's tiles. They can be deleted and made again.
- **The full picture:** decoded on a worker thread and kept in memory only, with the next and previous prefetched; never
  written to disk.
- **The metadata:** a cache table in `lumen.db` (path, size, date, width, height, date taken, orientation), so a rescan
  reads only files that are new or changed, as Game Share's ids are kept. The thumbnails and the table are caches; the
  photos stay where they are.
- **Scanning:** on a thread, as the games' scan is (`lm_library_scan_start`). Music's scan runs on the main thread, which
  thousands of photos on a USB drive would stall.
- **Pages:** a new page kind for the gallery grid and one for the viewer (`src/core/lm_app.h`), drawn by new parts of
  `ui/shell.rml`, `ui/shell.rcss` and `src/ui/shell.cpp`; the viewer hides the header and footer.

## The stages

Each ends with something that works, so it can stop there.

1. **The viewer.** The decode thread, fit to the screen, EXIF rotation, previous and next with prefetch, the caption.
   Opened from Files, and from a plain list of a folder's images under Menu > Photos.
2. **The gallery.** The thumbnail cache, albums, Photo folders, the `lumen.db` table, the scan thread, and a line
   saying "Making thumbnails: 120 of 900".
3. **Slideshow, zoom and pan, transitions.** The right-stick input, and the triggers as zoom.
4. **Extras, if wanted.** An idle screensaver (off by default, for a TV that can burn in), a photo as the background,
   marking favorites, copying from the viewer, `lumen.exif`.

## Risks (none of this is measured)

- **Decode speed on the console is the main one.** stb_image has no vector speed-up on the console's CPU, so a 12 to 24
  megapixel JPEG may take seconds. Mitigations, in order: the embedded EXIF thumbnail as an instant placeholder, the
  neighbours prefetched, the decode time logged (as the cover cache logs its makes), and, if it's still too slow, a
  reduced-size decode written for JPEG.
- **A hitch in the frame a photo appears.** `RenderXsdk::GenerateTexture` converts every pixel on the main thread, then
  uploads: for a 1920 by 1080 photo, 2 million pixels in one frame. The conversion would move to the worker thread (the
  image handed over already in the GPU's byte order, as DXT1 covers are handed over finished), leaving the main thread
  the upload.
- **Memory.** A 24 megapixel photo is about 96 MB while decoding. Decode one at a time, cap the size, keep three
  textures resident (the previous, this and the next).
- **USB.** A 10 MB photo can take about a second to read from a USB drive: the prefetch covers it.
- **The first thumbnail pass:** 1,000 photos, each needing a full decode, could take many minutes. Use embedded EXIF
  thumbnails for a first quick tile, then crop properly in the background, at a low priority, with the progress line.
- **Colour and odd files:** ICC profiles are ignored (sRGB assumed); a CMYK or damaged file shows "can't open".

## Tests

Pictures made with ImageMagick or PIL (both on the development PC), with the EXIF orientation written by hand:
- pixel checks of the fit, and of each of the eight orientations;
- previous and next, and the prefetch;
- thumbnails made once, and again only when a photo changes;
- the slideshow's timing on the simulated clock;
- zoom and pan by analog values, as the triggers' tests do (`lt:<n>`, `rt:<n>` and a stick equivalent);
- a 6000 by 4000 image under the memory checker;
- a zero-byte file and a damaged one;
- a folder of a few hundred small images, for the scan and the thumbnail pass.

Docs: this file becomes the description, with `docs/UI.md`'s Menu table, a console step in `docs/CONSOLE.md` that
measures the decode time and the hitch, and the roadmap.

## Decisions, with the defaults the plan assumes

1. **Gallery tiles:** crop to fill (default), or the whole photo with bars.
2. **The viewer:** full screen with a fading caption (default), or with Lumen's header and footer.
3. **Deleting from the viewer:** not in the first version (Files can delete), to avoid accidents.
4. **Default folders:** `\Photos` on the hard drive and the USB drives only (default), or `\Pictures` too.
5. **Order:** the viewer first, then the gallery (default), or the gallery first.
