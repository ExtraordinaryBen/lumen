# Changelog

What changed in each version, newest first. docs/ROADMAP.md has what's planned; the commit messages have the rest.

## 0.5.5: original Xbox games between consoles, and a file manager
- Files is a fuller file manager: icons, each drive's free space, a menu for what's selected (Y) and one for the folder
  (Start), sorting by name, size or date, Mark all, and Details, which adds up a folder's size. A opens a text file at once.
- Files: when a name is taken where something is pasted, Lumen asks whether to keep both, replace or skip. Replacing merges
  folders, and a file being replaced stays until the new one is whole.
- Files: a long copy shows its speed and the time left, and can be hidden to carry on while you do something else. A copy
  that won't fit says so before it starts.
- Questions are dialogs now, not pages: deleting, unsaved changes and removing a folder. Stopping a download asks first.
- Add folders works as Files does: folders only, the path at the top, and Start to add the one open or those marked. A on
  a game or music folder can open it in Files.
- The footer shows A only where it does something, and long names with an icon end in "..." instead of being cut.
- The original Xbox: Restart the console, which is what it does, instead of Exit to the Xbox dashboard, and Main screen
  shows has only what that console can.
- Wording is the same throughout: "in use", what couldn't be saved and why, and pages that say why they're empty.
- Plugins: `page:set_empty(text)`.
- docs/HIG.md: guidelines for Lumen's interface, for its own pages and plugins'.
- Game Share: each console says what it runs on, and an original Xbox is offered original Xbox games alone, never Xbox 360
  ones. Consoles on the network says what each is.
- Game Share: an Xbox 360's original Xbox games kept as packages can be downloaded to an original Xbox, as the files on the disc
  inside. Nothing is converted or copied on the 360 first. "My shared games" lists each once, saying it's for original Xboxes too.
- Original Xbox: Lumen no longer stops for good when new covers are made during a download.
- Game Share: a package changed in place by another tool no longer fails to verify at the end of a download.
- Game Share: several consoles can download from one at the same time. Before, the first kept it busy, and it disappeared
  from the others' lists until that download ended.
- Game Share answers, and stays on the other consoles' lists, while it makes and checks a download's files, which for a game of
  thousands took it away for up to half a minute. Finishing takes half as long.
- The original Xbox: downloading a game from two consoles at once no longer stops its network.
- The original Xbox: Consoles on the network works (a plugin couldn't reach Lumen's own Game Share there), and a connection
  failing in one part of Lumen no longer makes another drop its own.
- Original Xbox games in folders (with a `default.xbe`) are listed on the Xbox 360 as well, and shared between both consoles
  and a PC, named by their own titles.
- The original Xbox no longer lists Xbox 360 games and packages, which it can't start.

## 0.5.4: the games as cases in 3D
- Showcase shows the games as cases in 3D, with rounded edges, a sheen and the title on the spine, turning as you
  move along them. Other themes can have them too (docs/THEMES.md, "Cases in 3D").
- Moving along the covers is smoother: a new selection lays out its title and covers, not the whole page, and animations take
  less time.
- Original Xbox: pages draw faster, in every theme.
- Original Xbox: the cases' and covers' edges are smooth, not stepped.
- Original Xbox: in xemu, titles' letters no longer come out garbled while moving along the covers.
- Original Xbox: fixes for nxdk that aren't in it yet: sound that sometimes didn't start, animations timed by a clock that could
  go backwards, and faster reading and writing of files.
- A start on 3D models in the page, drawn only on a PC so far (docs/UI.md, "3D").

## 0.5.3: more homebrew, 7z packages, and a faster Glass
- Get homebrew lists six more apps, 27 in all: HarissaDC, HarissaCube, XenonNow, 360DiscScan, Orbit and OpenDash.
- Homebrew can come as a 7z as well as a zip, and plugins' `lumen.unzip` takes both (docs/PLUGINS.md).
- Glass draws its two lights from an image rather than as gradients, for the Xbox 360's frame rate; the original Xbox now shows
  them too.

## 0.5.2: themes, and a homebrew downloader
- Themes, chosen in Settings > Theme and shown at once: Lumen's own look, Glass, and Showcase, a shelf of overlapping
  covers over a glow. One's a folder in `themes/` with only the rules it changes (docs/THEMES.md).
- What was Settings > Theme, the colours, is now Settings > Color scheme, and works over any theme. Its lines in
  `lumen.ini` are `color =`; the old `theme =` ones are still read.
- Covers: a game XboxUnity's archive has no cover for gets one from a cover pack on GitHub, which has 559 more original
  Xbox titles and 581 more Xbox 360 ones. `tools/fetch_covers.py` does the same.
- A Clock plugin, Menu > System > Clock: the console's time from an internet time server (at each start, unless turned
  off), from a list of time zones with today's summer time rules, or typed. On the Xbox 360 the time zone is only shown for now.
- Plugins reach more of the console: `lumen.clock`, `lumen.set_time`, `lumen.set_time_zone`, `lumen.console` (kernel,
  memory, temperatures, language, region, tray), `lumen.set_tray` and `lumen.power`, and the event `"clock"`
  (docs/PLUGINS.md, "The console").
- Original Xbox: sound. The music player plays albums from `E:\Music`, `F:\Music` and `G:\Music` (tried only in xemu).
- Original Xbox: smoother, most of all the visualizer (about 29 to 59 frames a second in xemu), and the log says where each
  frame's time goes. The visualizer costs the Xbox 360 less too.
- Original Xbox: Menu > System shows the CPU's and board's temperatures (not yet tried on a console), and `os.date` and
  `os.time` work in plugins.
- Original Xbox: covers scroll more smoothly, as the graphics chip reads them compressed instead of the processor unpacking
  them first; each takes 64 KB of memory instead of 352. New covers are made only while nothing else needs the processor.
- At 480p the footer's hints fit on their line, and on the original Xbox they say White and Black, not LB and RB.
- A homebrew plugin, Menu > Games > Get homebrew (Xbox 360): finds, installs, updates and removes apps from xenosworks'
  signed catalogue, every file checked before any is put in place (docs/HOMEBREW.md).
- That plugin also has a list of Lumen's own, 21 apps linked straight from their authors, there even when the catalogue
  can't be had.
- Dialogs: a box over the page with words, a picture, a progress bar and buttons, for plugins (`lumen.dialog`).
  Long words scroll.
- For plugins: `lumen.sha256`, `lumen.verify` and `lumen.unzip` (which can rename what it unpacks), and `progress` for `lumen.http`.
- Apps installed by that plugin, or by xenosworks' Homebrew App Store, show among the games though their `.xex` isn't
  named `default.xex`.
- Covers for nine homebrew apps come with Lumen: the six in the catalogue, GOD Unlocker, GamePad 36ster and HDD
  Compatibility Fixer.
- docs/UI.md: how to put covers on a console that's never online.

## 0.5.0: the original Xbox
- Lumen builds for the original Xbox with nxdk, as `default.xbe` (docs/BUILDING.md, "The original Xbox"). Experimental: it
  has run in xemu, not yet on a console. Working there: the games (folders with a `default.xbe`, named from it) as a list
  or as covers, starting them, `lumen.db`, plugins, covers from the internet, HTTP and HTTPS, LuaSocket, FTP, Game Share
  (tried with a PC), and typing on an on-screen keyboard. Not there yet: sound, the disc drive, temperatures and the
  development server.
- A layout for 480p, `ui/480p.rcss`, added after `shell.rcss` on small screens, so themes work there too.
- A theme, Glass, in `themes/glass`.
- `lumen.platform` is `"xbox"` on the original Xbox.
- `lumen_host --size 640x480` draws the page at another size.

## 0.4.7: a slideshow
- Photos: Y starts a slideshow from the open picture, a new one every 5 s by default. X changes the interval (3, 5, 10
  or 30 s, kept as `photo_interval` in `lumen.ini`). B stops it. Each picture fades in over the last.
- Changing picture by hand fades too, quickly.

## 0.4.6
- Photos: animated WebP.

## 0.4.5
- Photos: animated GIF and APNG (animated PNG) play in the viewer.

## 0.4.4: photos
- A photo viewer, Menu > Photos, and A on a picture in Files: JPEG (progressive too), PNG, GIF, WebP, BMP and TGA, turned
  upright by their EXIF orientation, with a caption (name, size, date taken, camera).
- Quick: a reduced-size JPEG decode, two decoder threads, the folder made ready ahead in up to 100 MB, and the picture
  in the photo's own EXIF shown while the full one loads.
- `lumen.exif(path)` for plugins.
- Game Share's PC node is `lgsd` (it was `agsd`), and the protocol's names follow.

## 0.3.9
- An FTP server for the console's drives, on or off in Settings, with its own user and password.

## 0.3.5 to 0.3.8
- A Menu of areas in place of the long Settings page.
- The triggers scroll lists, by how far down they are held.
- A page's text for no items is shown whole.

## 0.3.0 to 0.3.3
- Covers cached as DXT1 textures, found on their own thread; names and covers fetched by plugins.
- Game Share between consoles running Lumen: a node inside Lumen, a plugin for its pages, downloads that carry on after a
  stop, covers shared between consoles.
- Net Disc's server, for consoles' virtual disc drives.
- Themes: the palette as variables, gradients and bevels, and 4x anti-aliasing.
- Plugins can save values, ask for text, declare settings and reload.
- Send a build to the console over the network, and read its log there (`tools/deploy.py`).
- Favorites and categories, a main screen that starts on what you choose, and Y on a game for its page.

## Before 0.3
- The library from `.xex` headers, cached in `lumen.db`; Games on Demand, arcade and original Xbox packages.
- A music player with a visualizer, and music CDs.
- Lua plugins with LuaSocket, `lumen.http`, and native plugins.
- A file manager and text editor, game folders chosen on screen, and Settings.
- RmlUi for the UI, in place of a first trial.
