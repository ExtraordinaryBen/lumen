# Roadmap

Each milestone is a build tested on a console. Console runs can be batched: work goes on on a PC, and each run covers
every milestone done since the last, through docs/CONSOLE.md's checklist. Since 0.3.0 a build can go to the console
over the network and its log come back the same way (docs/CONSOLE.md, "Working over the network"), so a console run
no longer needs the USB drive.

## Where it stands: 0.3.2

Seen working on a retail RGH console (December 2026):

- Start-up: the banner while it loads, no stale colours on the first frame, the games from `lumen.db` at once and
  scanned again in the background, with no slow frames: covers are looked for, read and made on the cover cache's
  thread and handed over in memory (0.1 ms each on the main thread, where reading them there took 10 to 50).
- The UI on RmlUi, the games as covers and as a list, covers from the cover cache (`cache\covers\`).
- The main screen starting on what Settings' Main screen shows says (the favorites, every game, or one kind), with
  the game launched last selected.
- The library: folder games, and Games on Demand, arcade and original Xbox packages, named from their headers.
- Launching folder games and packages (a package through XAM's `XamContentLaunchImageFromFileInternal`).
- Lua plugins, LuaSocket (UDP, TCP, broadcast), DNS, HTTPS with mbedTLS (the netcheck plugin's checks all pass; they
  run from Menu > System > Network check, no longer at start-up, where they held up a frame).
- The game folders chosen on screen.
- Game Share: the console and lgsd on a PC see each other, games listed by their names, downloads at about 9 MB/s
  wired, finished downloads scanned into the games. Games' ids kept in `lumen.db`, so a start reads only games new or
  changed since; a launch during its scan stops it in about half a second (it waited 3 to 5); a scan taking a while
  says "Game Share is starting up" in a toast.
- The development server and the network log: builds sent with `tools/deploy.py`, Lumen replacing itself and
  starting again.

Not yet tried on a console: the file manager and text editor, the music player, the visualizer and music CDs, game
discs, the theme editor, Net Disc's server, covers shared between consoles, and downloads started from On the
network (they've only been started from the gameshare plugin's pages there so far).

Known on the console: about 0.6 s of XAM's grey screen before xsdk shows Lumen's first frame.

## The original Xbox: 0.5.0

Built with nxdk since 0.5.0 (docs/BUILDING.md, "The original Xbox"), and tried only in xemu. Next, in this order:

1. A run on a console: the memory (64 MB), controllers, video modes, F: and G:, retail games' own icons, and whether music
   keeps up with the visualizer on (the log says `audio: ran dry` when it doesn't).
2. What's built but hardly tried there: favorites, settings, Files, Photos.
3. The development server (the sockets it needs are there). Sound is done, in xemu.
4. The disc drive: games first, then music CDs. Temperatures.
5. The look at 480p: larger covers for a 4:3 screen, shorter list rows, widescreen, smoothed edges; and a run at 720p.

Known: the log once gave a frame time of 4294942142 ms, so a clock there may step back.

## The kernel, for plugins

`lumen.clock`, `set_time`, `set_time_zone`, `console`, `set_tray` and `power` (docs/PLUGINS.md, "The console") are there on
the original Xbox, tried in xemu but for the tray and the temperatures, which it doesn't have. On the 360 they
read, and `set_time` sets the clock.

**The 360's writes, each tried on a console before the next.** Xenia's tables give the kernel's exports by number;
only a console says how they behave:

1. `lumen.set_time`: `NtSetSystemTime` (0xF9). Works, on 2026-12-23, but alone it's forgotten as the console is
   turned off, so the clock chip is set too: the SMC's messages 0x04 (read) and 0x85 (set), through
   `HalSendSMCMessage` (0x29). Kept through a power-off, with Lumen as the console's default dashboard.
   Aurora sets the clock from pool.ntp.org as it starts (its `NTPAtBoot` setting), which hides this in a test.
2. `lumen.set_time_zone`: `ExSetXConfigSetting` (0x18), settings 1 to 7 of the user category, laid out as the original
   Xbox's, and summer time's switch in the retail flags; or XAM's `XamSetTimeZoneInformation` (0x4AB). They're in flash
   memory, so: read them all and keep a copy first. newlib's TZ is set as Lumen starts, so it has to be set again.
3. Temperatures and the tray's state: `HalSendSMCMessage` (0x29), which only asks.
4. `lumen.set_tray`: `HalOpenCloseODDTray` (0x24). `lumen.power`: `HalReturnToFirmware` (0x28).

**Next, on both:**

| For plugins | Original Xbox | Xbox 360 | |
| --- | --- | --- | --- |
| Fan speed, read and set | the SMC, 0x05, 0x06 and 0x10 | `HalSendSMCMessage` | setting it can overheat a console: never under the system's own speed, and given back as Lumen ends |
| The light | the SMC, 0x07 and 0x08 | the ring of light, `HalSendSMCMessage` | harmless; a different shape on each |
| Rumble | SDL's | `XamInputSetState` | harmless |
| Video: the cable, widescreen, 480p, 720p | `XC_VIDEO`, `HalReadSMBusValue` 0x04 | `ExGetXConfigSetting`, `HalGetCurrentAVPack` (0x22) | reading first; a wrong mode leaves no picture |
| Controllers: which are in, their buttons in a page | what Lumen reads already | the same | the most useful to plugins |
| Drives: sizes, free space | what Menu > System reads already | the same | |

**Not planned:** calling any export by number, or reading and writing memory, from Lua. A wrong argument takes the console
down rather than the plugin, and the same calls reach the keys, the serial number and the flash memory a console
doesn't start without. A native plugin is the place for that, once xsdk loads them.

## Milestones

1. **Shell.** Boots, home menu, game list from folders, launching, Lua 5.4 plugins with pages, menu entries, tasks
   and timers, LuaSocket. Done, on a console.
2. **Library and look.** Done, on a console: the UI on RmlUi (RML and RCSS, TrueType text, images; docs/UI.md), and the
   games as covers, from local files, made once into textures in `cache\covers\`. Title IDs, versions and discs from
   `.xex` headers, with names and icons where the `.xex` isn't encrypted (retail ones are, so they're named by folder
   until a package or plugin names them). Games on Demand, arcade and original Xbox packages, named from their headers,
   with their thumbnails as icons. `lumen.db` (SQLite) caches the scan and keeps titles' names and icons; the games show
   from it at once and are scanned again in the background.
3. **Basics.** Settings saved to `lumen.ini` and editable on screen, a file manager, system information, game discs.
   - On a console: the main screen is the games, the favorites (X makes one) as covers or a list,
     LB and RB going through the kinds of game (and since, done on a PC: the favorites as one of them, Y opening a
     game's page); Start opens the Menu, an area a row (Games, Music, Game Share, Files, Plugins,
     Settings, System), for the rest. The game folders chosen
     on screen (Menu > Games > Game folders). What the main screen starts on (Main screen shows), and the game launched last
     selected when Lumen starts again.
   - Done on a PC, console run pending: game discs (an Xbox 360 or original Xbox game in the drive, first in the
     games and highlighted amber), and launches and exits held while the Guide is open, as ending under it hangs the
     console.
   - Done on a PC, console run pending: a file manager (Files): copy, move, rename, delete and new folders, several
     at once, the copying on a thread of its own with its progress shown, and after 0.5.4 menus, what to do about names
     already taken, sorting and details, in dialogs (docs/HIG.md); and a text editor, line by line through
     the on-screen keyboard.
   - Done on a PC, console run pending: system information on the System page: the kernel's version, memory free,
     and each drive's free space. Temperatures (and the console's model) need the SMC, through `HalSendSMCMessage`,
     which xsdk doesn't import yet.
   - Done on a PC, console run pending: an FTP server (docs/FTP.md): the console's drives to an FTP client on the LAN,
     for copying games, covers and music, on or off in Menu > Settings with its address, user and password.
   - Done on a PC, console run pending: photos, stage 1 (docs/PHOTOS.md): Menu > Photos lists the pictures in the photo
     folders, and a full-screen viewer (also from A on a picture in Files) turns each upright by its EXIF orientation,
     with a caption; a slideshow (Y) with a crossfade; `lumen.exif` for plugins. Planned next: the gallery of thumbnails, then zoom.
   - Later: categories of folders, such as emulators, each with folders of its own, as `[<category>]` sections of
     `lumen.ini`.
   - Done, and tried on the 360 on 2026-12-31: original Xbox games as folders with a `default.xbe` on the 360 too, in the Xbox
     category with the packages, shared by Game Share between both consoles.
4. **Plugin system, part 2.** Native plugins: `.xex` DLLs loaded with `XexLoadImage`, exporting one versioned table of
   C functions, for what Lua can't do fast. More Lua API: games' actions (Y on a game), settings pages,
   images, permissions per plugin.
   - Done on a PC, console run pending: a game's page, which Y on a game opens (Start, Favorite, Open its folder,
     what it is), with plugins' actions on it (`lumen.game_action`), the favorites now a category for LB and RB;
     plugins' settings pages (`lumen.settings`, from the plugin's page in Menu > Plugins > Manage plugins); a picture beside a
     plugin's page, the selected item's or the page's (`image`, `page:set_image`).
   - On a console: HTTP and HTTPS for plugins, `lumen.http`, on curl-xenon and mbedtls-xenon.
   - Done on a PC, console run pending: values a plugin saves (`lumen.store`, in `lumen.db`), text from the on-screen
     keyboard (`lumen.ask`), what a plugin says of itself on the Plugins page (`lumen.about`), `json.encode`, the
     `format` module, and reloading the plugins without starting Lumen again (Menu > Plugins > Manage plugins, and
     `tools/deploy.py --reload` or `--plugin <folder>`). docs/PLUGINS.md has a walkthrough, docs/PLUGIN_COOKBOOK.md
     recipes, `examples/plugins/random_game` the walkthrough's plugin.
   - Done on a PC: native plugins, `lumen.native` and `include/lumen_native.h`, as shared libraries. On the console
     they're system DLLs, which wait on an xsdk milestone for plugins' exports and loading one from a title
     (docs/xsdk-plugin-exports.md, a draft for xsdk).
5. **Game Share**: sharing games between the consoles on a LAN running Lumen, while Lumen runs and only then
   (docs/GAMESHARE.md).
   - On a console: the node in Lumen (`src/gameshare`, on a thread of its own, stopped before a game starts), the
     gameshare plugin's pages, every game folder shared (folder games and packages by their `<title ID>\<type>`
     folders), names, downloads with progress into the console's game folder or `Content\0000000000000000`, the
     download on the main screen and in the header, a finished download scanned in. lgsd on a PC scans its folders
     again every minute. Games' ids kept in `lumen.db` between starts; the folders scanned again when the games list
     changes; the scan stopped between games for a launch; a toast while a long scan runs.
   - Done on a PC, console run pending: On the network as a category of the games, each game's page with Download
     to this console and its space (protocol v4); covers shared between consoles (protocol v5), lgsd's `--covers`.
   - Done on a PC, console run pending: Net Disc's server, the game folders' ISOs over NetISO's protocol (TCP 4323)
     while Lumen runs, and in lgsd on a PC or NAS, for consoles' virtual disc drives (NetISO.xex, NetDisc360). Only
     from a dedicated source, never a console playing (docs/research.md, "Streaming games over the network").
   - Done on a PC, console run pending: a stopped download carried on from where it got to (after a game, or Lumen
     starting again), the downloads still to do kept in `lumen.db`; a queue of downloads (Download next, listed on the
     Download page, `/api/queue`); the name and download folder set on Menu > Game Share; On the network saying when no other
     console can be seen.
   - Paused (2026-12-10): Net Disc's other half, Lumen's own virtual disc drive (an xsdk plugin taking over
     `\Device\Cdrom0`), Lumen's "Play over the network", and extracted folders served as discs. What's done, what's
     needed and the first step: docs/research.md, "Where it stands".
6. **Music**: a music player for albums ripped to the hard drive or USB and for music CDs, with a visualizer of
   Lumen's own (docs/MUSIC.md). Done on a PC, console run pending:
   - albums from the music folders (MP3, FLAC, OGG, WAV), played on a thread of their own, Now Playing with pause,
     tracks, seeking, shuffle and stop; stopped as a game starts;
   - the visualizer, Milkdrop-style and Lumen's own (a feedback warp, the waveform or the spectrum over it), five
     presets. projectM itself can't run on the console (OpenGL only, and its presets' shaders compiled as it runs,
     where xsdk builds them with the title), though it could in lumen_sdl as a native plugin;
   - music CDs, through the kernel's CD-ROM requests on `\Device\Cdrom0`, which xsdk's imports already reach
     (`ObReferenceObjectByName`, `IoSynchronousDeviceIoControlRequest`), as Windows numbers them; on a PC, an image
     of a CD;
   - names and covers fetched by themselves (the "Covers and names online" setting): a music CD's album, artist and
     track titles from MusicBrainz by its disc ID, and its cover from the Cover Art Archive, through the bundled
     cdinfo plugin, kept in lumen.db; games' covers, and names for titles nothing else names, through the covers
     plugin, a few seconds after start and after a scan.
   - Done on a PC, console run pending: tags (ID3v1 and v2, Vorbis comments) naming albums, artists and tracks and
     putting tracks in order, `lumen.tags` for plugins; album art beside the albums and an album's tracks, from its
     folder or its tracks' tags, made smaller on the picture cache's thread (which plugins' pictures use too); music
     folders chosen on screen (Music > Music folders).
   - Later: CD-Text.
7. **Development.** Done, on a console: builds sent over the network by `tools/deploy.py` to the development server
   (`dev.txt`), the log over UDP (`net_log.txt`), slow frames logged with where their time went.
8. **Later.** Themes with a page of their own, RML as well as RCSS (stylesheets are chosen in Menu > Settings > Theme
   and colours in Color scheme, and docs/THEMES.md has what a theme can change and what it still needs from the code); title updates; a web interface; a plugin catalogue. DVD
   playback, researched and paused: docs/research.md, "DVD playback". SMB, planned for later with libsmb2 (a client
   to copy from a PC's or NAS's shares and play music from them; a server if a first test on the PC shows it can sign
   for Windows 11): docs/SMB.md. Photos, planned: a gallery of thumbnails and a full-screen viewer with a slideshow:
   docs/PHOTOS.md.

## Code health

- `src/core/lm_app.c` keeps the pages, the buttons, set-up and the frame; the games page and the library are
  `lm_games.c`, Game Share's part of the main screen `lm_netgames.c`, the Plugins pages and reloading `lm_plugins.c`,
  the System page `lm_system.c`. Each page's actions are its own module's `*_activate`.
- The host tests run as four parts side by side, about two minutes; `host_network` is most of it, HTTP and Game Share
  in turn, as Game Share's tests use the covers the HTTP part's covers plugin fetched.
