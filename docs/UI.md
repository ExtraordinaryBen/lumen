# Lumen's UI

Lumen draws its screen with [RmlUi](https://github.com/mikke89/RmlUi) 6.3: one page, `ui/shell.rml` (like HTML),
styled by `ui/shell.rcss` (like CSS), with TrueType text and images. RmlUi was picked after a trial on the console,
whose code is in the git history (the first commit).

## How it fits together

The core owns everything Lumen shows: the stack of pages, each page's items, which one is selected, the
notifications, and what the buttons do (`src/core/lm_app.c`, with the games page and the library in `lm_games.c`,
Game Share's download and On the network in `lm_netgames.c`, and each other page in a file of its own). The shell (`src/ui/shell.cpp`) only shows it. Each frame it
compares the top page with what the screen has and changes only what differs:

- a new page (or the games switching between list and covers) remakes the list;
- the same page with the same number of items updates the rows whose text changed, so a page that refreshes itself,
  like the netcheck plugin's results filling in, keeps its scroll;
- a new selection moves the `selected` class and scrolls it into view.

Plugin pages are core pages too, so they look like Lumen's own, and the plugin API (docs/PLUGINS.md) doesn't involve
RmlUi at all.

| Part | Where |
| --- | --- |
| The page and its look | `ui/shell.rml`, `ui/shell.rcss`, `ui/fonts/`, `ui/images/` |
| The page at 480 lines (the original Xbox) | `ui/480p.rcss`, added after `shell.rcss` on a screen under 640 lines |
| Dialogs | `ui/dialog.rcss`, under `shell.rcss`: rules for them there win |
| The shell: the core's pages on the page | `src/ui/shell.cpp` |
| Font engine on stb_truetype (instead of FreeType) | `src/ui/ui_font.cpp` |
| Files from Lumen's folder, RmlUi's log, image decoding (stb_image) | `src/ui/ui_system.cpp` |
| Console renderer on xsdk's GPU layer | `src/xbox/render_xsdk.cpp`, `rml.vert`, `rml.frag` |
| PC renderers: software (for tests and screenshots) and SDL3 (a window) | `src/host/render_soft.cpp`, `src/host/render_sdl.cpp` |

## What the page must have

The shell finds these by id and fills them; everything else in `shell.rml` and all of `shell.rcss` is free to change.
docs/THEMES.md has the classes the shell sets, the palette, and changing the look.

| Id | Filled with |
| --- | --- |
| `logo` | a `<logo>` element, which draws Lumen's mark, a sphere lit from the front, in its `color` and at its size (the stylesheet gives it the accent) |
| `path` | the open pages' titles, separated by `›`; the top one in `<span class="here">` |
| `clock` | the time, `HH:MM` |
| `download`, `download-fill`, `download-text` | Game Share's download, while one runs: `download` gets the class `active`, `download-fill` the width of its percentage, and `download-text` "Modern Warfare 2 · 42%" |
| `content` | gets the classes `covers` (the games as covers), `player` (Now Playing), `empty` (a page without items) and `pictured` (a page showing a picture) |
| `visualizer` | a `<visualizer>` element, which draws the music's visualizer stretched over its box while Now Playing is the top page; hide it otherwise |
| `list` | a `div.row#r<n>` per item, each holding `div.label` and `div.detail`; the selected row has `selected` |
| `empty` | the page's text for when it has no items |
| `photo`, `photo-view`, `photo-message`, `photo-caption` | the photo viewer, over the whole screen while the page is one (`body` has the class `photo`, which puts the header, list and footer away): `photo-view` and `photo-view2`, two layers so one picture can fade in over another (classes `on` and `top`), have the picture as its `decorator`, `image(lumen:photo/<n> contain center center)`, and the class `loading` while the next is made; `photo-message` says "Loading..." or why a picture can't be shown; `photo-caption`, which has the class `shown` while it shows, holds the name, the information and the buttons |
| `picture` | the picture beside a page's list (an album's art, a plugin's image), set as its `decorator`, `image(lumen:picture/<name> scale-down center top)`, while `content` has `pictured`; leave room for it beside `list` then |
| `cover-row` | a `div.cell#c<n>` per game, each holding `div.cover#v<n>`, between a `<case>` and a `<gloss>` element while its cover is loaded ("3D", below), which holds an `img` or a `div.blank` with the name (`div.blank.icon`, with an `img` before it, for an icon); the selected cell has `selected` |
| `cover-title`, `cover-count` | the selected game's name, and "6 of 16" |
| `hints` | `span.button.<a|b|x|y|bumper|start>` and what each does on this page; the first also has `first` |
| `version` | "Lumen 0.5.5" (not shown at 480 lines) |
| `toasts` | a `div.toast` per notification showing, oldest first |
| `dialog` | the dialog over the page (`shown` while there's one, `pictured` with a picture, `progress` with a bar), and in it `dialog-title`, `dialog-text` (a `div` a line, `.gap` for an empty one), `dialog-picture`, `dialog-fill` (the bar, its width), `dialog-status` and `dialog-buttons` (`.dialog-button`, the chosen one `.selected`); `footer` has the class `dialog` meanwhile. A page without a `dialog` gets one added |

The cover row's overflow must stay hidden: the shell scrolls it itself, easing the selected cover to the middle.

## The main screen

Lumen opens on the games: the favorites, as covers or a list (the Games show as setting), or every game when there
are no favorites yet (or what the Main screen shows setting says). Its title says which: "Favorites", "All games",
"Arcade". The game launched last is selected, when it's among those shown, so coming
back from a game finds it where it was; `lumen.db` keeps which it was.

| Button | |
| --- | --- |
| Left, right | along the covers (in a list: up and down, and left and right eight at a time) |
| LT, RT | scroll up or down by how far down the trigger is: a light touch moves one item, and held a moment longer it goes on, slowly when it's light and faster the further down, up to about 90 items a second all the way (the speed grows with the square of the depth, so there's fine control at the light end). Easing off slows it. Stops at the ends |
| A | start the game |
| X | make it a favorite, or no longer one; favorites are kept in `lumen.db` |
| Y | the game's page: Start, Favorite, Open its folder, plugins' actions for it, and what it is |
| LB, RB | the categories in turn: the favorites, every game, then Games on Demand, Arcade, Xbox and folder games, those there are, then On the network while Game Share runs (docs/GAMESHARE.md) |
| Start | the Menu, for everything else |

A game disc in the drive comes first in every view, favorites and kinds alike, its row or cover highlighted amber
rather than teal and its caption "Disc · 1 of N" (src/core/lm_disc.c). It's an Xbox 360 game (`default.xex`, its
title ID from the headers, its name from `lumen.db` when the title's known), or an original Xbox game (`default.xbe`,
whose certificate gives its name). A notification says when one goes in or comes out, the drive looked at every 2
s on a thread of its own; it can't be a favorite. On a PC, `$LUMEN_DISC` names a folder to stand in for the drive.

A Game Share download comes next in every view while it runs (docs/GAMESHARE.md): its row shows how far it's got, and
as covers its card has a bar and its percentage, its caption "Downloading · 42% · 3.0 GB of 7.0 GB · 2 of N". A on it
opens the Download page: its progress, speed, time left and consoles sending, and Stop download, which asks first. The header shows it
too, on every page, beside the clock. When it's done, the row is the game.

## Controls elsewhere

| Button | |
| --- | --- |
| D-pad or left stick | move; left and right go eight rows |
| LB, RB | eight up or down |
| LT, RT | scroll by how far down they are (above); lists of twenty rows or more show "LT RT scroll" with the button hints |
| A | choose |
| B | back |
| X | adding folders and in Files: mark; in the text editor: save |
| Y | in Files: a menu for what's selected or marked; in the text editor: one for the line |
| Start | in Files: a menu for the folder |

docs/HIG.md has the rules they follow, and pages, dialogs and words with them.

## System

System shows Lumen's version, the platform, the kernel's version, memory free (for Lumen, of the machine's), the
temperatures when the platform can read them, the IP address, each drive plugged in with its free space (on a PC, `/`
and the drive Lumen's folder is on), Lumen's folder, the database, and Game folders (below). Sizes are in binary
units: a GB is 1024 MB.

## Files

Files, in the Menu, is a file manager (src/core/lm_files.c). It starts at the drives (`hdd:\` and the rest; `/`
and Lumen's folder on a PC), each with its free space, and lists a folder's folders, then its files, with their sizes and
an icon for what each is. The header has the folder's path, a long one without its middle, and the footer how many
items there are, or are marked or waiting to be pasted, and the drive's free space.

| Button | |
| --- | --- |
| A | opens what's selected: a folder, a picture in the viewer, a text file in the editor; on any other file, Y's menu |
| B | up a folder, the one left selected; at the drives, closes Files |
| X | marks or unmarks an entry; marks stay while you go from folder to folder |
| Y | a menu for every marked entry, or for what's selected when none is |
| Start | a menu for the folder |

Y's menu has Open, View, Edit as text (a file of 256 KB at most with no zero bytes) or Start it (a `.xex`, or on the
original Xbox a `.xbe`), whichever fits, then Copy, Move, Rename, Delete and Details: where it is, when it changed, and its
size, a folder's added up as you watch.

Start's has New folder, Mark all, Unmark all and Sort by (name, size or date), and, once something's been copied or cut,
"Copy (or Move) ... here" first. What's to be pasted stays until it is, though Files is closed; "Don't copy after all"
forgets it.

When names are taken in the folder pasted into, a dialog asks once for all of them:

| | |
| --- | --- |
| Keep both | the new one gets a number, "name (2)"; selected first |
| Replace | a file takes the other's place, and a folder is merged into the one there: files of the same name are replaced, the rest stay |
| Skip | those are left where they are, and the others copied |

A file being replaced stays as it was until the new one is whole (it's written as `~lumen-copy.part` beside it), so one
cancelled or failed loses nothing. A folder is never replaced by a file, nor a file by a folder, nor a folder by one
inside it. Something copied into its own folder is always numbered. A copy that won't fit on the drive says so before it
starts, unless it replaces something.

Copying, moving and deleting run on a thread of their own (src/core/lm_fileops.c), one at a time. One that takes over 0.4 s
has a dialog with how far it is, its speed and the time left; Hide, or B, puts it away and it carries on, Files being closed
too, and Start's Show progress brings it back. Meanwhile Lumen won't start a game or exit. A move within a drive is a
rename, done at once. Delete asks first, with Cancel selected. Rename and New folder ask for the name with the on-screen
keyboard; names follow FATX's rules: 42 characters at most, none of `\ / : * ? " < > |`.

### The text editor

A on a text file shows it as its lines (src/core/lm_editor.c). A edits the selected line with the on-screen keyboard,
Y has a menu for inserting a line above or below it or deleting it, X saves, and B closes, asking first when there are
unsaved changes (the title has a `*`): Save, Don't save or Keep editing. The file's line endings, LF or
CRLF, and whether it ends in one, are kept. Lines over 1000 bytes are shown but can't be edited.

On a PC, `lumen_sdl` takes the text from the PC's keyboard, shown in the window's title (Enter gives it, Escape
cancels), and `lumen_host` from `type:<text>` and `type-cancel` steps.

## The Menu

Start on the games opens the Menu, an area a row, then Exit to the Xbox dashboard, or on the original Xbox, where
Lumen is the dashboard, Restart the console (src/core/lm_settings.c):

| Row | |
| --- | --- |
| Games | Scan for games, Game folders, the games' settings (below), and plugins' entries for games (the covers plugin's Fetch covers) |
| Music | the albums, as Back on the games opens them (docs/MUSIC.md); Music folders is on it |
| Photos | the pictures in the photo folders; A opens one full screen, left and right (or LB and RB) change picture, A puts the caption away and brings it back, Y starts a slideshow, X changes its interval, B stops it (docs/PHOTOS.md) |
| Game Share | on or off; while it's on, the gameshare plugin's pages, this console's name and where it downloads to (docs/GAMESHARE.md) |
| Files | the file manager (below) |
| Plugins | the plugins' own entries (`lumen.menu`), then Manage plugins: each plugin, how it loaded, its settings, Reload plugins |
| Settings | Theme, Color scheme, Clock and the FTP server (docs/FTP.md): on or off, and while it's on, its address, user and password; the look, and what isn't one of the areas' |
| System | what the console is, has and has in its drive (below), and plugins' entries for it (netcheck's Network check) |

Each setting is on one page, Games, Game Share or Settings. A on one moves it on to its next value, saved to
`lumen.ini` at once, its other lines left as they were:

| Setting | `lumen.ini` | |
| --- | --- | --- |
| Games show as | `games_view = list` or `covers` | the main screen as a list or as covers |
| Clock | `clock = 24h` or `12h` | "21:05", or "9:05 PM" |
| Main screen shows | `main_screen = favorites`, `all`, `god`, `arcade`, `xbox` or `folder` | what the main screen starts on, and goes back to when it's changed: the favorites (every game while there are none), every game, or every game of one kind on this console (Games on Demand, Arcade, Original Xbox or Folder games; On the network is only ever reached with LB and RB); a kind the library hasn't shows every game. The original Xbox has only the first two. LB and RB still change it until the next start |
| Scan for games at start | `scan_at_start = no` or `yes` | scan again at each start, in the background, the games showing from `lumen.db` meanwhile, rather than only when the game folders change |

Theme, on Settings, chooses a layout from `themes/`, and Color scheme the colours over it: presets, and a picker for
each colour, shown as they're picked (docs/THEMES.md). Game folders opens the page of that name. A value `lumen.ini` has that isn't one of a setting's is logged,
and the setting's default used.

## Game folders

Menu > Games > Game folders lists the folders the games are looked for in, each with how many games it has, and
"Add folders...", a browser of the drives (`hdd:\`, `usb0:\` and the rest; `/` and Lumen's folder on a PC) that shows
only folders. A opens a folder and B goes up. X marks folders, here or anywhere else, and Start's menu adds those marked, or
the folder open. A on a listed folder has a menu: Open it in Files, or Stop looking in it, which deletes nothing. Each change is
saved to `lumen.ini`, its other lines left as they were, and the games are scanned again (src/core/lm_folders.c).
With every folder removed, `lumen.ini` has `scan =`, so the defaults don't come back.

## Covers

With Games show as set to Covers, the games page shows them as a row of covers: the selected one larger and in the middle, its name and
place under the row. A game's cover is the first of these that exists:

1. `cover.jpg` or `cover.png` in the game's folder (for a package, the title ID's folder, or the folder that holds
   it);
2. `covers/<title ID>.jpg` or `.png` in Lumen's folder, the ID as eight hex digits (`covers/4D5307E6.png`);
3. `covers/<folder name>.jpg` or `.png` in Lumen's folder;
4. `ui/covers/`, by folder name and then by name, in small letters with `-` between words (`god-unlocker.png`): those
   that come with Lumen, for homebrew, which the sources below have none for (`tools/make_homebrew_covers.py` draws them).

Not by the name a game is shown by: it can change (a plugin can rename a title) and can hold characters a file's
name can't. A game without a cover gets a card with its name, and with its title's icon from `lumen.db` when there's
one, as `lumen:icon/<title ID>.png`, which Lumen's file interface makes in memory. The log says where each game's
cover came from. Cases' shape, about 5:7 (300x420, say), looks right. Only covers
within six places of the selected game are loaded, and ones more than ten places away are released, so a big library
doesn't fill memory.

A cover file isn't shown as it is: the cover cache (`src/ui/ui_covers.cpp`) makes it once into a 256x352 DXT1 texture,
45 KB, kept as a file of its own in `cache\covers\` beside `lumen.xex` (named by a hash of the image's path, and
holding that path and the image's size and date), and that is what's drawn, as `lumen:cover/<name>`. The console's GPU
samples DXT1 as it is, so showing a cover is an upload with nothing to decode, and each takes a twentieth of the
memory of the full image; the PC's renderers unpack it. All of the cache's reading and writing is on a thread of its
own: looking for a cover's image, reading its texture back or making it. The texture comes to the main thread in
memory, so showing it costs that a tenth of a millisecond; read there, a cover took 10 to 50 ms on the console while
the scan used the USB drive. The 96 textures used last are kept in memory, others read again on the thread when
wanted. Pictures beside a page go through a second such cache, the picture cache, into `cache\pictures\`: each fitted
into 400 by 400 (never made bigger), its shape and transparency kept, as uncompressed RGBA, drawn as
`lumen:picture/<name>`. The first time a cover is shown its card has the name, and the cover takes its place once found (or made). At most three covers are loaded in a frame, the nearest
the selection first, the others showing their cards a frame or two longer, so a screenful doesn't stall one. A page
remade (the games scanned again, say) keeps the covers it found, looking again only for new games, or after X scans
again or a plugin fetches covers. A cover is made again
when its file's size or date changes. The log has a line for each one made, with how long reading, decoding,
resizing, compressing and writing took. `cache\covers\` only holds what can be made again: deleting it is safe, and
a texture that can't be read is made again. Once the covers asked for at start are found, the cache looks on its
thread for textures whose images are gone and removes them (`ui: <folder>: <n> covers whose image is gone removed`),
keeping those whose folder isn't there either, as on a USB drive not plugged in; damaged ones are removed too. An
older Lumen's `covers.db` is removed. Without the folder, covers are decoded as they're shown.

Covers come from two places, asked in this order:

1. XboxUnity's community covers, as archived on archive.org in 2023: 440x600, for about 4,900 titles, some 700 of them
   original Xbox games.
2. For a title those have none for, the pack in
   [xbox360-nxe-boxart](https://github.com/fuwamocoanon/xbox360-nxe-boxart), at one fixed commit: 219x300, for about
   6,050 titles, 1,253 of them original Xbox games.

On the console the bundled covers plugin fetches them, through `lumen.http`: by itself, unless Covers and names online
is No, and with "Fetch covers" in Menu > Games, whose page shows what came; leave Games and open it again to see them.
Titles with a cover already are left alone. When archive.org doesn't answer, the plugin by itself tries again another
time, while Fetch covers takes the pack's. A `source.txt` in the plugin's folder can name other copies laid out the same
way: the archive's on its first line and the pack's on its second. With only a first line, no pack is asked.

### Covers without the internet

A cover on the console needs no network, so a console that's never online can have its covers copied over, by FTP or
on a USB drive, into the `covers` folder beside `lumen.xex` (`default.xbe` on the original Xbox). Make the folder if it
isn't there. Either way below, scan for games (Menu > Games) or restart Lumen afterwards.

**For the games you have** (the sharper covers, and little to copy): `tools/fetch_covers.py` fills `covers/` on a PC
with internet from the same two places, taking the title IDs from a `lumen.db` (copied off the console after Lumen has run there) or the command line:

```bash
python3 tools/fetch_covers.py covers --db lumen.db
```

It saves each as `covers/<title ID>.jpg`, skipping titles that already have one.

**For every game**: the pack, once downloaded. On its GitHub page choose Code > Download ZIP (about 150 MB), and unpack
it. Lumen looks for the files in `covers` itself, not in folders inside it:

- Original Xbox games: copy the files in `packs/OGArt/xdb` (1,253, 33 MB) into `covers`.
- Xbox 360 games: the files are in folders by the title ID's first four digits, so gather them first. On Linux or macOS,
  in the unpacked folder:

  ```bash
  mkdir -p covers
  find packs/OGArt/x360 -name '*.jpg' -not -path '*/5855/*' -exec cp {} covers/ \;
  ```

  That leaves out folder `5855`, 2,325 Xbox Live Indie Games. The consoles' hard disks (FATX) hold at most 4,096 files
  in a folder, and all of the pack is over 6,000; without the indie games, both kinds together fit.

A title with a cover isn't fetched again, so games covered by the pack keep its smaller covers even once the console
is online: delete a file from `covers` to have it fetched.

## On a PC

- `lumen_host` runs Lumen without a window. Its `screen` step prints the top page as text, and `shot:<file.png>` and
  `pixel:<x>,<y>` draw the UI in software, so tests can check what's drawn (`tests/run_host.sh`).
- `lumen_sdl` runs Lumen in a window with the keyboard or a gamepad, plugins and all (docs/BUILDING.md). Keys: arrows
  or WASD move, Enter or Space is A, Backspace is B, X is X, V is Y, Q and E are LB and RB, Tab is Start, M is Back,
  F12 saves a screenshot, Escape quits. Starting a game ends it, as on the console.

## On the console

Every 30 seconds the log has a line on how it runs:

```
frames: 1800: frame 16.67 ms (max 16.9), update 0.80 (max 2.10), render 1.20 (max 3.00); heap 2100 KB in use;
title memory 380 MB free of 512 MB; 4 textures, 1200 KB; up to 160 draws and 180 KB a frame; 0 draws skipped;
3 font faces, 400 glyphs, 192 KB atlases
```

- **frame**: the time between frames. 16.7 ms is 60 fps.
- **update**: the core, plugins, and RmlUi's layout and animations, on the CPU.
- **render**: building the frame's draws on the CPU, not the GPU's time.
- At its end, **refreshes without a new frame** since start, where the GPU or the CPU ran past a refresh (some during
  start-up are expected; more after it means the frame costs too much), and the longest wait for a front buffer.

If the UI can't start (a missing `ui\shell.rml` or font), a message in xsdk's bitmap font says so, and the log says
why.

### Frame rate

What costs a frame time while the page moves, and how a theme or a change to the page keeps it down:

- **Animate `transform` and `opacity`.** An element with only those two changing computes nothing else (a change of Lumen's to
  RmlUi, docs/BUILDING.md). Any other property has the element's every property computed again, each frame.
- **New text or images lay out only their own part of the page** where nothing around them can change, also Lumen's change. The part
  is the nearest element around them that has `overflow: hidden`, or a set `height` its contents fit in, and whose width doesn't
  come from its contents: it and those around it are plain blocks, or stretched items of a flex column, up to one with a width in
  `dp` or `px`. Not with floats in it, elements it doesn't position itself, or a scrollbar around it. If its size comes out
  different, the whole page is laid out, as always. That's why `#cover-title` and `#cover-count` are clipped, and a cell has
  a width and a height.

### How the console renderer works

- **Geometry** stays in CPU memory, already converted to the GPU's vertex format:
  - five words a vertex: the position, the colour as 0xAABBGGRR for `XSDK_VERTEX_UBYTE4N`, and the texture
    coordinate;
  - 16-bit big-endian indices.
- **Each draw copies its geometry** into the frame's 2 MB slot of a three-slot ring in GPU memory. A slot is reused
  once the GPU has passed its frame's fence. `xsdk_gpu_alloc` hands out 64 KB pages, too coarse for RmlUi's many
  small meshes.
- **Textures** are `XSDK_FORMAT_A8R8G8B8`, tiled, converted from RmlUi's RGBA bytes. A released texture is freed once
  the GPU has finished the frame after its release.
- **Drawing state:** premultiplied alpha blending (ONE, ONE_MINUS_SRC_ALPHA), a linear clamped sampler with a white
  texture for untextured draws, and the scissor. The projection moves everything half a pixel up and left, because
  xsdk uses D3D9's pixel centres.
- **Anti-aliasing:** the page is drawn at 4 samples a pixel (MSAA), smoothing every edge: rounded corners, borders,
  covers as they scale. 1280x720 at 4 samples doesn't fit eDRAM's 10 MB, so the frame goes in bands, xsdk's tiled
  passes (`src/xbox/main.cpp`): the draws are recorded once and run for each band, and each band's samples are averaged
  into its rows of the front buffer. The log says `render: 4x anti-aliasing, in 2 bands` at start, and once, at the
  120th frame, the frame's corner pixel against the background, a check that the bands reach the screen right. It
  keeps 60 fps with no refreshes missed after start-up. A frame that can't be tiled, or outgrows its recording (which
  then doubles), is drawn at one sample.
- **The PC's software renderer** anti-aliases the same way, 4 samples where Xenos puts them, so screenshots and the
  tests' pixel checks show what the console does; SDL's window doesn't.

## 3D

RmlUi multiplies nested transforms and perspectives without flattening them, so an element can put points of its own
in 3D through them and stay a part of the page: placed, turned, animated and layered by the stylesheet.
`src/ui/ui_model.cpp` has these:

- **`<case>`**, a game's case behind its cover (docs/THEMES.md, "Cases in 3D"), and **`<gloss>`**, over the cover, the
  light on it: shade and sheen in one layer. Cases of one size share one shape in 3D (`CaseShape`). Its pieces facing away
  are left out, so the rest never hide each other and no depth buffer is needed. Its rounded edges are two flat strips
  each, their colours blending. A case off the screen, and its `<gloss>`, is skipped. There are two ways to draw them:
  - The original Xbox's graphics chip has the shape once, and places and lights it itself: each case is a transform and 20
    constants (the shaders `lumen-case` and `lumen-gloss`, in `src/ogxbox/case.vs.cg` and `gloss.vs.cg`;
    `src/ui/ui_model.h` says what a renderer needs to have them too).
  - On the others the processor puts the corners on the screen and lights them, as one ordinary flat mesh, made again as
    the case turns.

  Both give the same picture, so a change to one's sums goes in the other too.

  The original Xbox doesn't smooth what it draws, so there a case's outline, and where its plastic meets the cover and the
  spine, get soft edges: strips a pixel wide that fade out, drawn with the `<gloss>` as they go over the cover
  (`Case::BuildEdges`, on the processor, made again as the case turns). `ui_model_soften_edges` turns them on, as
  `lumen_sdl` does too; the Xbox 360 and `lumen_host` smooth everything already. `lumen_host --soft-edges` tries them.
- **`<model src="x.obj" texture="x.png">`**, any mesh, fitted to the element's box, in its `color` or texture, turned by
  its `transform`: **a start, drawn only by `lumen_host` so far.** Elsewhere it's left out and the log says so. It reads
  Wavefront .obj files (positions, texture points, normals and faces; not materials), up to 65,535 vertices.

A renderer draws models by taking the shader `lumen-model` in `CompileShader`, whose parameter is the mesh, and drawing
it in `RenderShader`, which also brings the texture; `RenderSoft::RenderModel` is the one to follow. For the consoles that
needs a vertex shader taking 3D positions and normals (`ModelLight` has the light), and depth. On the Xbox 360,
depth takes as much eDRAM again as colour, so at 4 samples 720p would go from 2 bands to 3; drawing a model's
triangles sorted from the back, as small ones can be, would avoid it.

## Limits

- **Drawn:** solid colours, borders, rounded corners, images (PNG, JPEG, TGA, BMP), transforms and transitions, all
  anti-aliased.
- **Gradients:** `linear-gradient`, `radial-gradient` and `conic-gradient` decorators and their repeating forms, up
  to 8 colour stops, drawn as RmlUi's GL3 renderer draws them (src/ui/ui_system.cpp's `UiGradient`). The console
  draws them in a pixel shader (`src/xbox/rml_gradient.frag`, its 8 stops written out and `atan` a polynomial, as
  xsdk's shader compiler takes neither loops of data nor two-argument `atan`); the software renderer per pixel; SDL's
  window per vertex, exact for two stops over a rectangle.
- **Not drawn yet:** other `decorator: shader(…)`s, `box-shadow`, `filter`, `backdrop-filter`, `mask-image`. These
  need RmlUi's optional render functions: clip masks and layers. Clip masks also clip a transformed element's overflow
  and a cover's image to its rounded corners; without them, overflow inside a scaled element isn't clipped.
- **Fonts:**
  - No font effects (`font-effect: shadow/glow/outline`).
  - Kerning comes only from the font's `kern` and GPOS pair tables. There's no shaping, so no complex scripts.
  - Glyphs are drawn into each face's atlas when first used. Printable ASCII is ready at start-up, and others are
    added as they appear, which rebuilds that face's texture once.
- **Big lists:** opening the games page builds a row per game. With hundreds of games, that may take a noticeable
  moment on the console; the log's frame maximum will show it.
