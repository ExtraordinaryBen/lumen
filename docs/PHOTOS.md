# Photos: a viewer built, a gallery planned

Status: **stage 1 built** (2026-12-11), on a PC; a console run is pending, and nothing here has been measured on a
console. Stages 2 to 4 are planned. The plan below is the design; "Stage 1 as built" says what's there and where it
differs.

## Stage 1 as built

What works, tested on a PC (`tests/run_host.sh`, the main part; `tests/photo_make.py` makes the pictures):
- **Menu > Photos** lists every picture in the photo folders in one list, in order as people count (`IMG_9` before
  `IMG_10`, capitals and small letters alike), each with its folder and size. The photo folders are `lumen.ini`'s
  `photos = <folder>` lines, or the Lumen folder's own `photos`, then `hdd:\Photos`, `usb0:\Photos` and `usb1:\Photos`.
  There's no Photo folders page yet (stage 2), and the list is made on the main thread, capped at 4,000 pictures found
  and 1,500 rows shown.
- **The viewer**, full screen: A on a picture there, or A on a picture in Files (which lists the pictures beside it).
  Left and LB are the picture before, right and RB the next, round at the ends; A puts the caption away and brings it
  back; B goes back. The caption (name, where it is among the pictures, size, date taken, camera) shows for five
  seconds after each change.
- **Pictures:** PNG, JPEG (progressive too), GIF and APNG (animated ones play, below), WebP (lossy, lossless, with transparency, and animated), BMP and TGA. Each is read, decoded, turned upright by its EXIF
  orientation (all eight, tested), and made to fit 1920 by 1080 (never bigger) on a thread of its own
  (`src/ui/ui_photos.cpp`); the next and the one before are made ahead, and nothing is kept on disk. A 24 megapixel
  JPEG takes about 2.5 seconds in the test build, which has no optimisation and runs the sanitizers: the console's is
  unmeasured. Over 40 megapixels, 16384 pixels a side or 64 MB, or a file it can't read, the viewer says so.
- **`lumen.exif(path)`** for plugins: a JPEG's orientation, date taken, camera and size (docs/PLUGINS.md), built early as
  the tests' way of reading it.
- **The log** has a line for each picture opened, and for each made, with its sizes and where the time went:
  `photos: <path>: 6000x4000 shown at 1620x1080, orientation 6 (read 1, decode 1059, resize 1461, turn 3 ms)`.

**Reduced decode.** A JPEG is decoded at 1/2, 1/4 or 1/8 size when the picture will be shown smaller than that (the most
that leaves it at least as big as shown): `stbi_load_jpeg_scaled_from_memory`, an addition to `third_party/stb/stb_image.h`
that shrinks each 8x8 block in the DCT (4x4, 2x2 or its DC alone), so a 12 megapixel phone photo (shown at 1440 by 1080)
is decoded at 2000 by 1500. The first console run, before it, took about 1.1 s to decode and 0.8 s to resize a 12
megapixel JPEG and 8.3 s to decode a 24 megapixel one of 17 MB. Against a box-filter shrink of the full decode, the mean
difference is 1 to 3 levels of 255. The log's `decoded at WxH` says what was decoded.

**Keeping them.** Two threads make the pictures (one reads while the other decodes). The viewer asks for the whole
folder, in order: this one, then those around it, nearest first and two ahead (the way it's going) for each one behind.
The loader makes them in that order and keeps as many as fit 100 MB (`PhotoLoader::BUDGET`; the console has over 400 MB
free after it starts), counting those not made yet at the average of those made. As the viewer moves, the farthest are
let go and the nearer made, so stepping either way, back and forth, or a slideshow going on through the folder, finds the
next already made. Leaving the viewer lets all of it go. On the console each is made ready for the texture on the thread
that makes it (`UI_ARGB_MAGIC`), so the main thread only uploads it: the first run showed 130 ms of the frame a photo
appeared in, 81 of it the upload.

**Quicker to appear.** One file is read at a time (a USB drive reads two at once slower than one after the other; the
first console run had a 3 MB file taking 1.7 s to read beside another, 0.7 s alone), decoding still on both threads. The
first two pictures wanted get a preview first: the small JPEG many cameras write into the EXIF (usually 160 by 120), read
from the file's first 128 KB and shown blurred, filling the screen, until the picture itself is made; the log has a
`preview WxH from its EXIF` line. The resize skips the division by 255 for opaque pixels, all of a photograph's.

**Animations.** An animated GIF, APNG or WebP has every frame decoded, composited as the file says (disposal and blending), made
to fit and made ready as a still is, and kept with its delays (`Photo::more`, `delays`); the viewer shows the frame for
how long the picture has been on screen, round and round (a frame of 10 ms or less is given 100, as browsers do). Frames
are as the file holds them, up to 64 MB of them and 400 (`PhotoLoader::MAX_ANIMATION`, `MAX_FRAMES`); a longer one is cut
short and the log says so. Each frame is its own texture, made as it's shown. The caption says how many frames there are.
An animated WebP is read by libwebp's animation decoder (its demux library), which composites each frame onto the canvas;
as a still, say to a cover or a plugin, it is its first frame.

**Slideshow.** Y starts it from the open picture: every interval (3, 5, 10 or 30 seconds, 5 unless X has changed it and
lumen.ini has `photo_interval`) the next picture in the folder fades in over the last, round at the end, until Y or B
stops it (B stops it first, a second B leaves). The caption stays away unless A brings it; left and right still change
picture, and restart the interval. The interval counts from when a picture is on the screen, and it waits for the next
to be made (the whole folder is being made ahead already), so a slow USB read never shows a blank. A change of picture by
hand fades too, in 0.2 s; in a slideshow, 0.6. The shell holds two picture layers (`photo-view`, `photo-view2`): the new
one, on top, goes from clear to opaque with RmlUi's opacity transition, and the old one's texture is let go when it ends.
The music goes on.

Not yet, from the plan: the Photo folders page, the gallery, zoom and pan.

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
- **Formats:** (as built: PNG, JPEG, GIF, WebP, BMP and TGA; not HEIC, TIFF or camera RAW.) PNG, JPEG (progressive too), BMP and TGA, which Lumen already decodes; GIF as a still (its first frame) is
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
| X | | the slideshow's interval: 3, 5, 10, 30 s (**built**) |
| Y | actions: slideshow, details | the slideshow, started or stopped (**built**); later actions: rotate, details, reset the zoom |
| B | back | stops the slideshow, then back |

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
