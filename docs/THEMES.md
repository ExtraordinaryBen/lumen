# Themes

Lumen's look is the files in `ui/`: the page (`shell.rml`), its stylesheet (`shell.rcss`), the fonts and the images.
The code fills the page and never sets a colour or a size, so all of the look can change without touching C. This
is for anyone changing Lumen's own look or making one of their own. docs/UI.md has how the shell works.

Two things can be chosen on the console, apart from each other:

- **A theme** is a layout: where things are, their sizes and shapes. Settings > Theme lists Lumen's own look and the
  folders in `themes/`. Each is a stylesheet put over Lumen's own, so it has only the rules it changes.
- **A color scheme** is the colours, over whichever theme is on: Settings > Color scheme, with presets and a picker.

- [A first theme in ten minutes](#a-first-theme-in-ten-minutes)
- [Color schemes](#color-schemes), on the console
- [Themes](#themes): choosing one, and what's in its folder
- [The palette](#the-palette), every colour and what it paints
- [Gradients and bevels](#gradients-and-bevels)
- [Recipes](#recipes): a gradient background with a glow, glass panels, glossy buttons, bigger covers, and more
- [The stylesheet](#the-stylesheet) and [the page](#the-page): what's free to change, and what the code needs
- [Trying a theme](#trying-a-theme) on a PC

## A first theme in ten minutes

1. **Pick colours on the console.** Settings > Color scheme: choose a preset to start from, then change any colour with the
   picker, each change shown at once. Set "Background, bottom" apart from "Background" for a gradient. Your colours
   are saved in `lumen.ini` as `color =` lines. If colours are all you want to change, you're done.
2. **Go further in RCSS.** Make a folder `themes/<name>/` with a `theme.rcss` in it, and put only the rules you change
   there: try the [recipes](#recipes) below, one at a time.
3. **See it on a PC.** Put the folder in `build/host/dist/Lumen/themes/`, choose it in Settings > Theme, and take a screenshot with `lumen_host`, or drive
   it in `lumen_sdl`'s window ([Trying a theme](#trying-a-theme)). RmlUi's complaints about a rule it can't use come
   in the log as `rml: warning:`.
4. **Put it on the console.** Copy the folder into `themes\` beside `lumen.xex`, and choose it in Settings > Theme.

The palette's colours stay the color scheme's to change, so a stylesheet that uses `var(--accent)` and the rest for
its colours keeps working with every preset.

## Color schemes

Settings > Color scheme changes the palette on screen, each change shown at once (src/core/lm_theme.c):

- **Presets**: whole palettes. Lumen (the stylesheet's own), Midnight, Ember, Forest, Grape, Rose, Graphite, Daylight,
  Paper and High contrast. Each is a background, text and an accent; the other colours are worked out from those,
  the disc and the buttons' colours kept. Lumen's is the palette of whichever theme is on. The one in use says so, and Settings shows its name, or Custom. A preset's
  background is one colour; "Background, bottom" then fades it into another, for a gradient background.
- **Each colour**, its swatch and code beside it, opens the colour picker:

| Row | |
| --- | --- |
| Hue, Saturation, Lightness | left and right change it (5° or 2%), LB and RB more (30° or 10%) |
| Type a color code | `#rrggbb`, `#rgb` or `#rrggbbaa`, with the on-screen keyboard |
| The default | the stylesheet's colour, put back |
| Teal, Mint, ... Black | twenty swatches |

A colour keeps its alpha through the picker unless a code gives one, so the see-through ones stay see-through. The
scrollbar follows the accent while it's the accent's colour. B closes the picker and saves.

The changed colours are kept in `lumen.ini`, one line each, the stylesheet's values for the rest:

```ini
color = accent #ff7a45ff
color = background #1a1210ff
```

Before themes could be chosen these were `theme = accent #ff7a45ff` lines. Those are still read, and moved to `color`
lines at the next change. Lumen's preset leaves `color =` alone. The shell sets these on the page's `body`, over the stylesheet's, so the
editor works with any stylesheet that has the palette: the defaults it shows and goes back to are read from it as it
loads. A stylesheet's palette value that isn't `#rrggbb` or `#rrggbbaa` is logged, and Lumen's own used for it.

## Themes

Settings > Theme lists Lumen's own look, then each folder in `themes/`, beside `lumen.xex`, that has a `theme.rcss`. One
chosen is shown at once and kept in `lumen.ini` as `theme = showcase` (`theme =` for Lumen's own look). If its folder has
gone, or its stylesheet doesn't load, Lumen's own look is used and the log says so.

| In `themes/<name>/` | |
| --- | --- |
| `theme.rcss` | the theme's rules, over `ui/shell.rcss`: a rule here wins over one there of the same weight |
| `480p.rcss` | if there's one, more rules for the original Xbox's 480 lines, after `ui/480p.rcss` |
| images | what its rules name |

The folder's name is letters, digits, `-` and `_`, up to 31 of them, and is what the page shows: `night-shelf` is "Night
shelf". A theme can't bring its own page (`shell.rml`) or fonts yet.

| Included | |
| --- | --- |
| `glass` | The header and the page as see-through panels with a bright top edge, over two soft lights |
| `showcase` | The games as cases in 3D on an overlapping shelf, the selected one in front, over a glow in the accent; lists as a column of cards; the hints on a pill |

**An image's path** is from the stylesheet's folder, `image(glow.png)`, unless its `decorator` has a `var()` in it
anywhere: RmlUi then works it out late, from the page's folder, so it has to be `image(../themes/<name>/glow.png)`.
`image-color` tints an image, so a white one with `image-color: var(--accent)` follows the color scheme.

## Three levels

| Change | Where | Can break |
| --- | --- | --- |
| The colours | the palette, set on `body` in `theme.rcss` | nothing |
| Sizes, spacing, fonts' sizes, where things are | the rest of `theme.rcss` | the cover row, if its rules below aren't kept |
| What's on the screen and in what order | `ui/shell.rml`, Lumen's own: not part of a theme | anything, if an id the code fills goes missing |

Start at the top and go down only as far as the theme needs.

## The palette

`shell.rcss` starts with the palette as RCSS variables on `body`, which RmlUi 6.3 supports as CSS does (`--name`,
`var(--name)`). The rest of the stylesheet uses only these, so a theme that only recolours changes this block and
nothing else.

| Variable | Default | Colours |
| --- | --- | --- |
| `--background` | `#0e1420` | the screen |
| `--background-end` | `#0e1420` | the screen's bottom: the background fades into it from the top, so set apart from `--background` it makes a gradient; the same colour for none (Settings > Color scheme, "Background, bottom") |
| `--text` | `#dfe6ee` | text, the clock, the page you're on in the path |
| `--text-dim` | `#8a97a8` | the path's other pages, rows' details, an empty page's text |
| `--text-soft` | `#a9b6c6` | the footer's hints and status, "6 of 16" under the covers |
| `--text-faint` | `#6f7d8f` | the version |
| `--accent` | `#4fc3b0` | the selected row and cover, the edge of a card without a cover and of a notification, and the logo |
| `--accent-soft` | `#4fc3b0a0` | the scrollbar; a see-through `--accent`, kept apart as RCSS can't add alpha to a variable |
| `--on-accent` | `#0e1420` | text on `--accent`, and on the buttons in the hints |
| `--disc` | `#e8a33c` | the game in the disc drive when selected, where the others have `--accent` |
| `--disc-dim` | `#7a5a24` | the disc's cover's border when not selected |
| `--surface` | `#172133` | behind a cover, seen while it loads and on cards without one |
| `--border` | `#263347` | covers' borders when not selected |
| `--card-text` | `#c4cfdc` | the name on a card without a cover |
| `--toast` | `#1b2638f0` | notifications |
| `--overlay` | `#0e1420b0` | Now Playing's rows over the visualizer |
| `--overlay-text` | `#e6edf5` | their text |
| `--track` | `#ffffff12` | the scrollbar's track |
| `--button-a`, `-b`, `-x`, `-y` | green, red, blue, yellow | the face buttons in the hints, the controller's own colours |
| `--button-other` | `#c4cfdc` | LB RB, Start, Back and the d-pad in the hints |

Colours are `#rrggbb` or `#rrggbbaa`. A light theme also needs `--on-accent` and the `--overlay` pair looked at.

## Gradients and bevels

Elements can have gradients as well as solid colours, through RCSS's `decorator` property:

```css
decorator: linear-gradient(180deg, #ffffff40, #ffffff00);              /* top to bottom */
decorator: radial-gradient(circle at 50% 0%, #4fc3b030, #4fc3b000 60%);  /* a glow from the top middle */
decorator: conic-gradient(from 90deg, red, yellow, red);                 /* round a centre */
```

- **A decorator draws over the element's `background-color`,** and under its text and children. So a gradient of
  see-through colours on top of a solid colour shades it, whatever that colour is. That's how the look's bevels work:
  `.button`, `.row.selected` and `.blank` keep their palette colour as the background, with a white sheen fading to
  a faint shadow drawn over it. A theme's accent or button colours change, and the bevel suits them still.
- **Several decorators,** separated by commas, are drawn in order, the first on top. The page's own background is
  `linear-gradient(180deg, var(--background), var(--background-end))` on `body`, which is solid while the two
  colours are the same.
- **Colours can be palette variables** (`var(--accent)`), so a gradient follows the color scheme. A colour with
  alpha (`#rrggbbaa`) is see-through; `#ffffff00` is white at nothing, the usual end of a sheen.
- **Up to 8 colour stops** a gradient; positions in `%` or lengths. `repeating-linear-gradient` and the other
  repeating forms work too.
- **Rounded corners** (`border-radius`) shape the gradient as they shape the background.
- **Radial and conic gradients aren't the same everywhere.** The Xbox 360 and `lumen_host` draw them. `lumen_sdl` works
  colours out only at an element's corners, so a glow in the middle of the screen is missing there, and the original Xbox
  fills the element with the first colour. For a glow that's the same on all, use an image, as `showcase` and `glass` do.
- **Not drawn:** `box-shadow`, `filter` and `mask-image`. A soft edge or a glow can be had with an image, or with a radial
  gradient fading to nothing where those are drawn.

## Recipes

Each goes in a theme's `theme.rcss`. All of them were tried on a PC, together and alone, without RmlUi complaining.

**A gradient background with a glow.** The palette's two background colours make the gradient; a radial glow of the
accent at the top lights it from behind the header.

```css
body {
	--background: #10142a;
	--background-end: #2a1440;
	decorator: radial-gradient(circle at 50% 0%, #4fc3b02e, #4fc3b000 55%),
		linear-gradient(180deg, var(--background), var(--background-end));
}
```

**A glass header.** A rounded panel behind the logo, the path and the clock, lighter at the top.

```css
#header {
	padding: 0 14dp;
	border-radius: 14dp;
	decorator: linear-gradient(180deg, #ffffff12, #ffffff00);
}
```

**Glass notifications.** See-through, so the page shows through them.

```css
.toast {
	background-color: #ffffff17;
	decorator: linear-gradient(180deg, #ffffff1f, #ffffff00);
}
```

**Glossy buttons.** A hard edge half way down, as on old-style glossy buttons, over each button's own colour.

```css
.button {
	border-radius: 11dp;
	decorator: linear-gradient(180deg, #ffffff8c, #ffffff26 49%, #ffffff00 51%, #00000040);
}
```

**A pill for the selected row,** brighter at its left.

```css
.row.selected {
	border-radius: 22dp;
	decorator: linear-gradient(90deg, #ffffff38, #ffffff00 70%), linear-gradient(180deg, #ffffff20, #00000020);
}
```

**Bigger covers.** The selected cover is drawn 1.2 times its size, so the row it's in has to be tall enough for that:
here 280dp covers, 336dp when selected, in a 360dp row.

```css
.cell {
	width: 200dp;
	height: 280dp;
}

#cover-row {
	height: 360dp;
}
```

**Cases in 3D.** Each cover can be the front of a case: a `<case>` element under it in the cell draws the spine, with
the game's title, the other sides and the back, once the theme shows it and gives it a depth. Turn the `.cell`, so the
two turn together, and give `#cover-row` a `perspective`, how far away the viewer is.

```css
#cover-row {
	perspective: 1300dp;
}

.cell.selected {
	transform: translate3d(0dp, 0dp, 130dp) rotateY(24deg);
}

case {
	display: block;
	case-depth: 30dp;              /* 0, no case, unless set */
	case-round: 4dp;               /* how far its edges round off, outside the cover; 0 for sharp ones */
	case-gloss: 0.18;              /* the sheen that crosses the cover as it turns, from 0 to 1 */
	case-shadow: #000000c0;        /* on the shelf under it */
	case-color: #3f7d4a;           /* the plastic */
	spine-color: #dfe5e2;
	background-color: var(--background);  /* what a see-through or dimmed cover darkens towards */
	color: #20262b;                /* the title, in the element's font */
	font-size: 17dp;
}
```

The code lights the sides, the edges and, with a gloss, the cover, by how they're turned. The row cuts off what's outside
it, so leave room under the covers for the edge and the shadow. The gloss is a see-through layer over every cover, which
the graphics chip draws one by one: leave it out if a theme is slow.

On the original Xbox, which doesn't smooth edges, a case's outline and its cover's are softened. The `<gloss>` element does
that, so keep it displayed, even with `case-gloss: 0`. A cover's own edge isn't softened where there's no `case-round`.

A case can't be seen from behind yet: the cover would show through its back. Where cases overlap, give the nearer the
higher `z-index`, as nothing is sorted by depth. `themes/showcase` has the whole of it.

**No bevels.** For a flat look, take the decorators off.

```css
.button, .row.selected, .blank {
	decorator: none;
}
```

## The stylesheet

Everything after the palette is free to change, within what the renderers draw and what the cover row needs.

- **The screen is 1280x720** on the console and in `lumen_sdl`'s window, which scales it, and `dp` is a pixel at
  that size. `body`'s padding (36dp top and bottom, 64dp at the sides) keeps everything inside a TV's title-safe
  area: keep text inside it.
- **On the original Xbox it's usually 640x480**, where `dp` is 0.75 of a pixel and `ui/480p.rcss` is added after your
  `theme.rcss`: the sizes of text, rows and the footer there are its own, in pixels, and its rules win over yours. A
  `480p.rcss` in the theme's folder is added after that.
  See it on a PC with `lumen_host --base <folder> --size 640x480 wait:300 shot:480p.png`.
- **Read from a sofa.** Text under 18dp is hard to read on a TV, and thin text on a busy cover harder still.
- **What's drawn:** solid colours, gradients (`decorator: linear-gradient`, `radial-gradient`, `conic-gradient` and
  their repeating forms, up to 8 colour stops, `var()` colours included), borders, rounded corners, images,
  transforms and transitions, all anti-aliased. `box-shadow`, `filter`, `mask-image` and font effects are not, on
  either renderer; docs/UI.md, "Limits". A rule using one is ignored rather than failing, so it's easy to miss: check
  on screen. The look's bevels are see-through gradients drawn over an element's colour (a white sheen at the top, a
  shadow at the bottom), so they suit any theme colour: `.button`, `.row.selected` and `.blank` have them.
- **The cover row** (`#cover-row`) must keep `overflow: hidden`, as the code scrolls it itself to ease the selected
  cover to the middle. Its side padding is what lets the first and last covers reach the middle. Covers' size and
  spacing (`.cell`) are free: the code measures them.
- **Fonts** are the family `LatoLatin`, regular and bold, loaded by the code from `ui/fonts/LatoLatin-Regular.ttf`
  and `-Bold.ttf`. A theme can replace those two files with another font's (keeping their names, and the family name
  in `shell.rcss` matching the font's), but can't add a third yet.

## The page

`shell.rml` can be laid out as a theme likes, as long as the ids the code fills are there; docs/UI.md, "What the
page must have", lists them. The code also sets these classes, which the stylesheet can style:

| Class | On | When |
| --- | --- | --- |
| `selected` | `.row`, `.cell` | the selected row or cover |
| `near`, `mid`, `far` | `.cell` | how far a cover is from the selected one: beside it, the next, and the rest |
| `far3` to `far6` | `.cell.far` | that many places from it, to stack covers that overlap |
| `before` | `.cell` | a cover to the left of the selected one |
| `disc` | `.row`, `.cell` | the game in the disc drive |
| `status` | `#footer` | the page has a status: `#status` shows in `#version`'s place |
| `menu`, `wordless` | `#dialog` | a menu, its `.dialog-button`s one under another; a dialog without words |
| `covers`, `player`, `empty` | `#content` | the games as covers; Now Playing; a page without items |
| `here` | a `span` in `#path` | the page you're on |
| `button` with `a`, `b`, `x`, `y`, `bumper` or `start` | a `span` in `#hints` | a button's name; `bumper` for LB RB and the d-pad, `start` for Start and Back |
| `first` | the first `.button` | so it has no space before it |
| `blank`, `blank icon` | in a `.cover` | a game without a cover: its name, with its title's icon above when there's one |
| `toast` | in `#toasts` | a notification |
| `kind-icon` | a `span` at the start of a `.label` in Files, with a class for what the row is: `drive`, `folder`, `file`, `text`, `image`, `music`, `program`, `archive` or `mark` | white pictures, coloured by `image-color` |
| `swatch` | a `span` at the start of a `.label` | a colour, the Color scheme page's; the code sets its `background-color` |
| `download` | `.cell`, and the `.blank` card in it | Game Share's download on the games; the card holds `div.download-bar` with `div.download-fill#card-fill`, whose width the code sets, and `div.download-percent#card-percent` |
| `active` | `#download` | a download runs: the header's bar and line show |
| `network`, `away` | `.row`, `.cell` | a game on the network, on On the network; `away` too when its console has gone |

Images the code names: `images/music-cd.png`, the cover of a music CD in the drive. The page's own images are the
page's to change. The logo isn't an image: `<logo>` is an element the code draws, a sphere in its `color` (`#logo`
sets it to `var(--accent)`), at whatever size `#logo` gives it.

## Trying a theme

- `lumen_sdl` shows it in a window with the keyboard or a gamepad (docs/BUILDING.md). Close and start it again to see
  a change; it doesn't reload the page.
- `lumen_host` draws it without a window: `shot:<file.png>` saves the screen after the steps before it.

  ```bash
  cd build/host/dist/Lumen
  ../../lumen_host --base . wait:300 shot:games.png start wait:200 shot:settings.png
  ```

- `$LUMEN_DISC`, naming a folder with a `default.xex` or `default.xbe`, puts a game in the disc drive, to see
  `disc`'s colours.

The build copies `ui/` and `themes/` into `build/host/dist/Lumen/` each time, over what's there: keep a theme in
`themes/`, or give one you're trying in the build's copy a name of its own.

## Contributing

**A change to Lumen's own look** goes in `ui/`. With it:

- screenshots before and after of the games as covers and as a list, Settings, Files, a music album, Now Playing,
  and a game in the drive;
- `tests/run_host.sh` still passing. It checks a few pixels' colours in the default look (the selected row, the
  background), so a change of those colours updates the checks too, saying why.

**Fonts and images** must be free to redistribute, with their licence beside them (as `ui/fonts/OFL.txt`) and a line
in THIRD_PARTY_NOTICES.md. Nothing from another dashboard's skins, nor Microsoft's button art.

## Not there yet

What themes need from the code, open to contributions:

- **A theme's own page**, `themes/<name>/shell.rml`, for what's on the screen and in what order.
- **Sharing a color scheme**: the colours saved as a file, or as a theme's palette.
- **A theme's own fonts**, named in the theme instead of in `src/ui/shell.cpp`.
- **The hints' words in an element** of their own (`<span class="what">`), so they can be styled apart from the text
  around them.
- **Button glyphs** as images, for themes that want them over the coloured names.
- **Reloading the page** in `lumen_sdl` with a key, to see a change without starting again.
