# The RmlUi trial

Milestone 2 moves Lumen's look to [RmlUi](https://github.com/mikke89/RmlUi): screens written as RML (like HTML) and
styled with RCSS (like CSS), with controller navigation built in, so themes can be plain files. Before Lumen is built
on it, this trial puts one RmlUi page on the console and measures it. If it runs well, RmlUi becomes Lumen's UI. If not,
Lumen falls back to Dear ImGui (imgui-xenon), and only the trial is lost.

`lumen_trial.xex` is separate from `lumen.xex`, which is unchanged.

## What's in it

| Part | Where |
| --- | --- |
| The page: tiles, the game list or covers, a details panel, a clock, live frame times | `trial/trial.rml`, `trial/trial.rcss` |
| Input, the library, the timings | `src/trial/trial.cpp` |
| Font engine on stb_truetype (instead of FreeType) | `src/ui/ui_font.cpp` |
| Files from Lumen's folder, RmlUi's log, image decoding (stb_image) | `src/ui/ui_system.cpp` |
| Console renderer on xsdk's GPU layer | `src/xbox/render_xsdk.cpp`, `rml.vert`, `rml.frag` |
| Console entry point | `src/xbox/trial_main.cpp` |
| PC renderer (software, saves PNGs) and runner | `src/host/render_soft.cpp`, `src/host/trial_main.cpp` |
| Checks on the PC | `tests/run_trial.sh` |

RmlUi 6.3 is in `third_party/rmlui` as released, built without FreeType, its samples or its Lua plugin. The fonts are
Lato (SIL Open Font License, `trial/fonts/OFL.txt`), taken from RmlUi's samples. `trial/images/logo.png` comes from
`tools/make_logo.py`.

## Running it on the console

1. Build `build/xbox/dist/Lumen` (docs/BUILDING.md) and copy the folder to the console as before. It now also holds
   `lumen_trial.xex` and `trial\`.
2. Launch `lumen_trial.xex` from your dashboard. It lists games from `lumen.ini`'s `scan =` lines, or from Lumen's
   default folders.
3. Move around for a minute: across the tiles, down into the games, to the end of the list and back, A on a game,
   B back up. Hold down on the list to see the repeat.
4. Press Back (or choose Exit) to end it, then send back the log beside the `.xex`. Its first line gives the log's
   path; it is most likely `lumen_trial.log`.

| Button | |
| --- | --- |
| D-pad or left stick | move (RmlUi's spatial navigation) |
| LB, RB | eight games up or down |
| A | choose (on a game it only says what it would start) |
| B | from the list back to the tiles |
| Y | the list or the covers |
| Back | end the trial |

## The cover view

Y lays the games out as a row of covers instead of the list: the focused cover larger and in the middle, its name and
place ("6 of 16") under the row. Left and right move along it, LB and RB eight at a time, up goes to the tiles, and
down from the tiles comes back to the same game (in the list too). It's the same game elements styled differently
(`#main.covers` in `trial.rcss`), so a theme can change either view.

A game's cover is the first of these that exists:

1. `cover.jpg` or `cover.png` in the game's folder;
2. `covers/<folder name>.jpg` or `.png` in Lumen's folder.

A game without one gets a card with its name. Cases' shape, about 5:7 (300x420, say), looks right. Only covers within
six places of the focused game are loaded, and ones more than ten places away are released, so a big library doesn't
fill memory. Fetching covers from the internet is for later (a plugin's job).

## Trying it on a PC

`lumen_trial_sdl` (docs/BUILDING.md) shows the same page in a window, drawn by SDL3's renderer, and plays like the
console:

```bash
build/release/lumen_trial_sdl [--base <dist/Lumen>] [--games <folder>]... [--no-vsync]
```

The base defaults to `dist/Lumen` beside the program, and the games to its `games` folder; `--games` can be given
more than once. A game is a folder with a `default.xex` in it, as on the console.

| Key | Button |
| --- | --- |
| arrows or WASD | D-pad |
| Enter or Space | A |
| Backspace | B |
| V | Y: the list or the covers |
| Q, E (or Page Up, Page Down) | LB, RB |
| Escape | Back: end the trial |
| F12 | save a screenshot, `lumen_trial_<n>.png` in the current folder |

A gamepad works as on the console. The window can be resized; the page stays laid out at 720p and is scaled. A PC's
timings say nothing about the console's speed, but they show that RmlUi's work stays small and memory stays level.

## What to check

The screen should look like the screenshot `tests/run_trial.sh` takes on a PC: a dark page, "Lumen" with a round logo,
four tiles with the focused one teal and slightly larger, the game list on the left and details on the right, and
button hints at the bottom.

1. **It starts.** The log shows `trial: display 1280x720`, then
   `trial: RmlUi 6.3 ready in <n> ms: initialise …, fonts …, document …, <n> games …, first layout …`.
   - A red message in the bitmap font, "The RmlUi trial didn't start": the log's `rml: error:` lines say why.
2. **The drawing:**
   - Text is smooth, not blocky. Rounded corners are round.
   - The logo is a soft teal disc, not a square.
   - The focused tile grows and fades to teal.
   - The list scrolls, with its top and bottom rows clipped at the edges.
   - Wrong colours (red and blue swapped, for example), missing text, or rows drawn outside the list are renderer
     bugs. Say what you see, and a photo helps.
3. **The covers** (Y), with a few covers copied into game folders:
   - They show with the right colours, not stretched oddly or blurred.
   - Moving along the row is smooth. Loading a cover takes a JPEG decode on the console's CPU, so watch the log's frame
     maximum while moving quickly through games with covers.
   - Cover images are any size, unlike the fonts' atlases. If covers show as garbage or nothing while names and the
     logo are fine, that's the renderer's handling of odd texture sizes.
4. **Moving.** Each move shows up in the log as `trial: focus <id>`: `tile-games`, `tile-plugins` and so on, and
   `game0`, `game1` and so on.
5. **Speed.** Every 5 seconds the log has a line like this:

   ```
   trial: 300 frames: frame 16.67 ms (max 16.9), update 0.80 (max 2.10), render 1.20 (max 3.00); 3 font faces, …;
   heap 2100 KB in use; title memory 380 MB free of 512 MB; 4 textures, 1200 KB; up to 160 draws and 180 KB a frame;
   0 draws skipped
   ```

   The footer shows the same timings live. What they mean:
   - **frame**: the time between frames. 16.7 ms is 60 fps.
   - **update**: RmlUi's layout, animations and input, on the CPU.
   - **render**: building the frame's draws on the CPU, not the GPU's time.

## What decides it

RmlUi suits Lumen if, while moving around:

- frames stay at 16.7 ms (60 fps), the maximum included;
- update plus render stay under about 8 ms on average, leaving half the frame for plugins and the rest of Lumen;
- it starts in under a second;
- heap and texture memory stay level over a few minutes (no climb);
- nothing is drawn wrongly.

If frames hold at 60 fps but the CPU times are high, a release build of RmlUi with `RMLUI_TRACY_PROFILING` off (it
already is), fewer animated properties, or caching the list as one texture are options before giving up.

## Limits of the trial's renderer and fonts

- **Drawn:** solid colours, borders, rounded corners, images (PNG, JPEG, TGA, BMP), transforms and transitions.
- **Not drawn yet:** gradients and other `decorator: shader(…)`s, `box-shadow`, `filter`, `backdrop-filter`,
  `mask-image`. These need RmlUi's optional render functions: clip masks, layers and shaders. Clip masks also clip a
  transformed element's overflow; without them, overflow inside a scaled element isn't clipped.
- **Fonts:**
  - No font effects (`font-effect: shadow/glow/outline`).
  - Kerning comes only from the font's `kern` and GPOS pair tables. There's no shaping, so no complex scripts.
  - Glyphs are drawn into each face's atlas when first used. Printable ASCII is ready at start-up, and others are
    added as they appear, which rebuilds that face's texture once.
- **Navigation:** automatic navigation stays inside a scroll container (RmlUi's rule). So the first game names the
  Games tile as its `nav-up`, every cover does in the cover view, and the code sets the tiles' `nav-down` to the last
  focused game. Lumen's real pages will do the same, or use 6.3's `nav: tree-order`.

## How the console renderer works

- **Geometry** stays in CPU memory, already converted to the GPU's vertex format:
  - five words a vertex: the position, the colour as 0xAABBGGRR for `XSDK_VERTEX_UBYTE4N`, and the texture
    coordinate;
  - 16-bit big-endian indices.
- **Each draw copies its geometry** into the frame's 2 MB slot of a three-slot ring in GPU memory. A slot is reused
  once the GPU has passed its frame's fence. `xsdk_gpu_alloc` hands out 64 KB pages, too coarse for RmlUi's many
  small meshes.
- **Textures** are `XSDK_FORMAT_A8R8G8B8`, tiled, converted from RmlUi's RGBA bytes. A released texture is freed once
  the GPU has finished the frame after its release.
- **Drawing state:**
  - premultiplied alpha blending, ONE and ONE_MINUS_SRC_ALPHA;
  - a linear, clamped sampler, with a white texture for untextured draws;
  - the scissor.
  - The projection moves everything half a pixel up and left, because xsdk uses D3D9's pixel centres.
