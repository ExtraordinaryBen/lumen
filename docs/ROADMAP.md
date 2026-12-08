# Roadmap

Each milestone is a build tested on a console. Console runs can be batched: work goes on on a PC, and each run covers
every milestone done since the last, through docs/CONSOLE.md's checklist.

1. **Shell.** Boots, home menu, game list from folders, launching, Lua 5.4 plugins with pages, menu
   entries, tasks and timers, LuaSocket. Bitmap font. Tested on a PC; console run pending.
2. **Library and look.**
   - Done on a PC, console run pending: the UI on RmlUi (RML and RCSS, TrueType text, images; docs/UI.md), and the
     games as covers, from local files. Title IDs, versions and discs from `.xex` headers, with names and icons
     where the `.xex` isn't encrypted (retail ones are, so they're named by folder until a package or plugin names
     them). Games on Demand, arcade and original Xbox packages, named from their headers, with their thumbnails as
     icons. `lumen.db` (SQLite) caches the scan, so start-up doesn't rescan, and keeps titles' names and icons.
3. **Basics** (this one). Settings saved to `lumen.ini` and editable on screen, a file manager, system information
   (temperatures, free space), screenshots.
   - Done on a PC, console run pending: the main screen is the games, the favorites (X makes one, Y shows every
     game) as covers or a list, LB and RB going through the kinds of game; Start opens Settings, the menu for the
     rest (the plugins' entries, Files, Plugins, System, scanning, the settings, Exit).
   - Done on a PC, console run pending: game discs (an Xbox 360 or original Xbox game in the drive, first in the
     games and highlighted amber), and launches and exits held while the Guide is open, as ending under it hangs the
     console.
   - Done on a PC, console run pending: a file manager (Files): copy, move, rename, delete and new folders, several
     at once, the copying on a thread of its own with its progress shown; and a text editor, line by line through
     the on-screen keyboard.
   - Done on a PC, console run pending: system information on the System page: the kernel's version, memory free,
     and each drive's free space. Temperatures (and the console's model) need the SMC, through `HalSendSMCMessage`,
     which xsdk doesn't import yet.
   - Done on a PC, console run pending: the Settings page (how the games page starts, the clock's format, scanning
     at each start), each saved to `lumen.ini` as it's changed, its other lines left as they were.
   - Done on a PC, console run pending: the game folders chosen on screen (System > Game folders), through a folder
     browser that adds several at once, saved to `lumen.ini`.
   - Later: categories of folders, such as emulators, each with folders of its own, as `[<category>]` sections of
     `lumen.ini`.
4. **Plugin system, part 2.** Native plugins: `.xex` DLLs loaded with `XexLoadImage`, exporting one versioned table of
   C functions, for what Lua can't do fast. More Lua API: games' actions (Y on a game), settings pages,
   images, permissions per plugin.
   - Done on a PC, console run pending: HTTP and HTTPS for plugins, `lumen.http`, on curl-xenon and mbedtls-xenon.
   - Done on a PC: native plugins, `lumen.native` and `include/lumen_native.h`, as shared libraries. On the console
     they're system DLLs, which wait on an xsdk milestone for plugins' exports and loading one from a title
     (docs/xsdk-plugin-exports.md, a draft for xsdk).
5. **Game Share**: sharing games between the consoles on a LAN running Lumen, while Lumen runs and only then
   (docs/GAMESHARE.md).
   - Done on a PC, console run pending: the node in Lumen (`src/gameshare`, on a thread of its own, stopped before a
     game starts), the Game Share setting and `gameshare_*` lines, and the UI as the bundled gameshare plugin:
     browsing, downloading with progress, stopping, the consoles and the shared games; a finished download is in the
     games at once when its folder is scanned.
   - Done on a PC, console run pending: every game folder shared, as the games list finds them: folder games, and
     Games on Demand, arcade and original Xbox packages by their `<title ID>\<type>` folders, downloaded into the
     console's `Content\0000000000000000` (protocol v3).
   - Done on a PC, console run pending: Game Share on the main screen: the download in progress on the games and in the
     header, and On the network, a category of the games with the network's games by their covers, each one's page
     with Download to this console and its space; title IDs and kinds in the game record (protocol v4).
   - Done on a PC, console run pending: covers shared between consoles while Game Share runs, each asking the others
     for those it lacks (protocol v5); agsd's `--covers`.
   - Done on a PC, console run pending: Net Disc's server, the game folders' ISOs over NetISO's protocol (TCP 4323)
     while Lumen runs, and in agsd on a PC or NAS, for consoles' virtual disc drives (NetISO.xex, NetDisc360). Only
     from a dedicated source, never a console playing (docs/research.md, "Streaming games over the network").
   - Later: Net Disc's other half, Lumen's own virtual disc drive (an xsdk plugin taking over `\Device\Cdrom0`), and
     network games in the games list; extracted folders served as discs; a stopped download picked up where it was
     rather than started again; the name and download folder set on screen.
6. **Music**: a music player for albums ripped to the hard drive or USB and for music CDs, with a visualizer of
   Lumen's own (docs/MUSIC.md).
   - Done on a PC, console run pending: albums from the music folders (MP3, FLAC, OGG, WAV), played on a thread of
     their own, Now Playing with pause, tracks, seeking, shuffle and stop; stopped as a game starts.
   - Done on a PC, console run pending: the visualizer, Milkdrop-style and Lumen's own (a feedback warp, the waveform
     or the spectrum over it), five presets. projectM itself can't run on the console (OpenGL only, and its presets'
     shaders compiled as it runs, where xsdk builds them with the title), though it could in lumen_sdl as a native
     plugin.
   - Done on a PC, console run pending: music CDs, through the kernel's CD-ROM requests on `\Device\Cdrom0`, which
     xsdk's imports already reach (`ObReferenceObjectByName`, `IoSynchronousDeviceIoControlRequest`), as Windows numbers
     them; on a PC, an image of a CD.
   - Done on a PC, console run pending: names and covers fetched by themselves (the "Covers and names online"
     setting): a music CD's album, artist and track titles from MusicBrainz by its disc ID, and its cover from the
     Cover Art Archive, through the bundled cdinfo plugin, kept in lumen.db; games' covers, and names for titles
     nothing else names, through the covers plugin, a few seconds after start and after a scan.
   - Later: CD-Text, album art for ripped albums on the pages, tags (ID3, Vorbis comments) for titles and artists, music folders chosen on screen.
7. **Later.** Themes as RCSS stylesheets and RML layouts, chosen on screen (the palette is already RCSS variables,
   changed on screen in Settings > Theme with presets and a colour picker, and docs/THEMES.md has what a theme can change and what it still needs from the code), title updates, a web interface, a plugin catalogue. DVD
   playback, researched and paused: docs/research.md, "DVD playback".
