# Lumen on the console

## What you need

An RGH or JTAG Xbox 360 with DashLaunch, and a way to copy files to it (FTP or a USB drive).

## Install

1. Build `build/xbox/dist/Lumen` (docs/BUILDING.md), or take a release.
2. Copy the whole `Lumen` folder to the console, for example to `Hdd:\Lumen\`. It holds `lumen.xex`, `lib\`, `ui\`,
   `plugins\`, `cacert.pem` and `lumen.ini.example`.
3. Optionally choose your game folders: on screen in Menu > Games > Game folders, or by copying `lumen.ini.example` to
   `lumen.ini` and listing them. Without either, Lumen looks in
   `hdd:\Games`, `hdd:\Apps`, `hdd:\Content\0000000000000000`, `usb0:\Games` and `usb1:\Games`. In those, a folder
   holding a `default.xex`, or an original Xbox game's `default.xbe`, is a game, and so is a Games on Demand, arcade or original Xbox package laid out as
   `<title ID>\<type>\<file>` (with its `.data` folder beside it), there or in a folder in them.
4. Launch `lumen.xex` from your current dashboard to try it.
5. To boot into it, set DashLaunch's default to it in `launch.ini`, **only once it works when launched by hand**:

   ```ini
   [Paths]
   Default = Hdd:\Lumen\lumen.xex
   ```

To go back, remove that line (over FTP if need be) and reboot.

## Working over the network

Once Lumen is on the console, the log and new builds can go over the network rather than on a USB drive.

**The log, as it's written.** Put a `net_log.txt` beside `lumen.xex` holding the PC's address and a port, such as
`192.168.1.196 7371`, and run xsdk's receiver on the PC (`python3 ~/xsdk/tools/net_log.py --out net_log`). Every line
of the log comes to the PC as Lumen writes it, printed and kept in `net_log/`, a file a run. It goes over UDP, so
Lumen never waits on the PC; allow UDP on that port through the PC's firewall (with firewalld,
`firewall-cmd --zone=<the LAN's zone> --add-port=7371/udp`).

**New builds.** Put a `dev.txt` beside `lumen.xex` holding a token of your choosing (letters and digits), and a port
after it if not 7372: `sesame42`. While it's there, Lumen takes new builds on that port (src/core/lm_dev.h), and

```bash
python3 tools/deploy.py <the console's address> --token sesame42
```

sends every file of `build/xbox/dist/Lumen` (lumen.xex last) and starts Lumen again as the new build, in a few seconds.
`lumen.ini`, `lumen.db`, `cache\` and `covers\` aren't in the build, so they stay as they are. As `lumen.xex` can't be
replaced while it runs, the new one comes as `lumen-update.xex`: started, it copies itself over `lumen.xex` and starts
that, and the next start removes it. One that came while Lumen was left running and was started from the dashboard
instead is started then. The server writes only in Lumen's folder, and only for a request carrying the token, but
anyone on the LAN with the token can replace Lumen: remove `dev.txt` when you're done developing.

## Controls

| Button | |
| --- | --- |
| D-pad or left stick | move; on the covers, left and right go along them |
| A | choose; on the games, start one |
| B | back |
| X (on the games) | make the game a favorite, or no longer one |
| Y (on the games) | the favorites, or every game |
| LB, RB (on the games) | the kinds of game in turn; elsewhere, eight rows up or down |
| Start (on the games) | Settings: plugins' entries, Files, Plugins, System, Scan for games, the settings, Exit |
| X, B (adding folders) | mark a folder, to add several at once; go up a folder |
| X, Y, B (Files) | mark; the actions for what's selected or marked; go up a folder |
| A, X, Y, B (editing text) | edit the line with the on-screen keyboard; save; a line's actions; close |

## First run: what to check

Lumen writes `lumen.log` beside `lumen.xex`. Send it back after a run, and `lumen.db` too if the library looks wrong.
Each step below gives what the log or the screen should show. Run 1 to 10 on the first start, then 11 and 12.

1. **It starts.** The log has, in this order, `display 1280x720`, `lumen 0.5.5 on xbox360, from game:\`,
   `lua: Lua 5.4.7 ready`, the two `rml: font ui/fonts/LatoLatin-...` lines and `ui: RmlUi 6.3, 1280x720`.
   From the second start on, the games come from `lumen.db` at once (`library: <n> games from lumen.db`), and with Scan
   for games at start on, or the game folders changed, are scanned again in the background
   (`library: <n> games scanned in <ms> ms, in the background`), the games page already showing; when the scan finds
   the games `lumen.db` had, that line ends `; none changed`, and nothing is saved or shown again. A frame of 100 ms or
   more logs where its time went: `slow frame: the core took ...` (buttons, the scan, Game Share, files and music,
   plugins, the menu), `slow frame: the UI took ...` (the page, covers, layout, scrolling) or `slow frame: drawing
   took ...`; a frame that loaded images ends with how many, their reading, decoding and uploading, and the slowest.
   Send those lines: they say what holds the first frames up.
   While it loads, the screen shows "Lumen" in teal over the page's dark blue, with "Finding your games and
   plugins..." and then "Loading the screen..." under it, and the log a `start:` line for each. Say how long each
   showed, and what the screen showed before the banner.
   - Black screen and no log: the `.xex` didn't start. Black screen with a log: its last line says where it stopped.
   - A message on screen saying RmlUi, the fonts or `ui\shell.rml` failed: the `ui\` folder didn't come across
     whole, or the log's `ui:` or `render:` lines say what did.
2. **Drawing.** The main screen as on a PC (docs/UI.md): "Lumen" and its logo at the top left, "All games" beside it
   (or "Favorites" once there are some), a clock at the top right, the games as a list, and the button hints at the
   bottom. Start opens the Menu: Games, Music, Game Share, Files, Plugins, Settings, System, Exit; Games has Scan for
   games, Game folders, the games' settings and Fetch covers, System has Network check. Text is smooth, not blocky, and the selected row has a teal bar behind it. Say if anything is missing,
   misplaced, the wrong colour, or flickers, and take a photo of the screen.
   - The log should have no `rml: error` or `rml: warning` lines, and no `render:` lines.
3. **The controller.** Up, down, left, right and A move and choose. B goes back. Holding a direction repeats. LB and
   RB jump eight rows on a long list.
4. **The library.** `library: hdd:\Games: <n> games` for each folder, then `library: <n> games scanned in <ms> ms`.
   Send that time: it's the first scan, which reads every `.xex`'s headers.
   - Packages are listed by the names in their headers, with "Games on Demand", "Arcade" or "Xbox" and their title
     ID beside them.
   - Retail games are listed by folder name with their title ID beside them; the log has
     `library: <folder>: title <ID>, encrypted, so no name from it` for each. Homebrew is listed by the name in its
     `.xex`.
   - A line `library: <path>: <reason>` for a `.xex` Lumen couldn't read: send these, with what the game is.
   - `db:` lines mean `lumen.db` couldn't be written or read; say what they say.
   - Menu > Games > Game folders lists the folders with their games. "Add folders..." should list the drives the console
     has (`hdd:\`, and `usb0:\` and the rest when plugged in). Open one, mark a folder or two with X, and add them:
     the log says `config: lumen.ini saved with <n> scan folders`, and the games are scanned again.
   - System: Kernel should read 2.0.17559.0 (or whatever your console's kernel is), Memory a few hundred MB
     free of 512 MB, and Drives each plugged-in drive's free space, which should match the Xbox dashboard's (it
     counts in decimal GB, Lumen in binary, so Lumen's figures look about 7% smaller). Temperatures say "not
     available" for now.
   - Files: open `hdd:\`, then Lumen's folder. Open `lumen.ini` as text, edit a line with the on-screen keyboard
     (it should open with the line in it), and save with X. Make a folder (Start, New folder), copy a game's folder
     into it (Y, Copy, open the new folder, Start, Copy ... here), hide its progress and bring it back (Start, Show
     progress), then delete the copy. Send the
     log's `files:` and `editor:` lines, and say how fast the copy went.
   - Settings: change each setting once. The clock at the top right turns to "9:05 PM" style; the log has
     `config: <key> = <value>` for each; on the next start the games show as you set it.
5. **Covers.** Set Games show as to Covers in Menu > Games: the games show as covers, left and right moving along them.
   X makes a game a favorite; LB and RB go through the favorites, every game and each kind. Y on a game opens its
   page: Start, Favorite, Open its folder, and what it is. LT and RT scroll by how far down you press: a light tap
   is one item, held a moment it goes on slowly, and the further down, the faster (about 90 items a second all the way);
   try them in a long list such as Files on the hard drive, and say if the pace feels wrong at either end.
   A game with `cover.png` in its folder, or `covers\<title ID>.png` in Lumen's folder, shows it; the others show a
   card with their name (and their icon, for homebrew whose `.xex` has one). The log has a `ui: <folder>: ...` line
   per game saying where its cover came from. Scrolling through a long list should stay smooth.
   - The first time, each cover shows as a card with the name, then turns into the cover a moment later, and the log
     has `ui: cover <file>: made from <w>x<h> in <ms> ms (read ..., decode ..., resize ..., compress ..., write ...)`
     for it. Send those lines: they're what making covers costs on the console. The next time, covers show at once,
     from `cache\covers\`.
6. **Launching.** Choose a game: it starts. Afterwards the console returns to your dashboard. Try one of each kind
   you have: a folder game, a Games on Demand one, an arcade one and an original Xbox one. A package is started as
   the dashboard starts one, through XAM's export 0x257 with the package's kernel path and `default.xex` (or
   `default.xbe` for an original Xbox game) inside it; the log has `launch: package <path>, its <file>`. Handed to
   the loader as a file, as before, one went to the stock dashboard (`exit: status 0, launching launch:\4D530004`).
   An original Xbox game in a folder is handed to the loader as its `default.xbe`; Blinx, downloaded from a PC by Game Share, played so on 2026-12-31 (it needs the console's Xbox compatibility files).
   If one doesn't start, send the `launch:` lines and say what the screen did; a `refused` line has XAM's code.
7. **Plugins.** `plugin cdinfo: loaded`, `plugin clock: loaded`, `plugin covers: loaded`, `plugin gameshare: loaded` and
   `plugin netcheck: loaded`. (hello is an example now, in `examples/plugins/`: a `plugins\hello` left on the drive by
   an older Lumen still loads, and can be deleted.)
8. **Sockets.** Open "Network check" in Menu > System: it runs netcheck's checks, showing each and logging `PASS:`/`FAIL:`
   lines, then `checks: <n> passed, <m> failed`. These say what XAM's sockets do for a title:
   - `UDP broadcast send`: broadcasts leave the console (Game Share's discovery needs this).
   - `TCP loopback round trip`: 127.0.0.1 works inside the console, to a socket listening on every address (the 360
     can't bind 127.0.0.1 or its own address: both gave `Address not available` on the first run).
   - `TCP on the LAN address round trip`: a title can listen and be connected to.
   - Game Share's control API, which the gameshare plugin talks to, does the same: where 127.0.0.1 can't be bound the
     log has `control API: 127.0.0.1 can't be bound here, ...` and it listens on every address, closing connections
     from other machines (`control API: refused a connection from ...`).
   - `DNS example.com`: name lookups work (needs internet).
   - `HTTPS example.com` and `HTTPS refuses an expired certificate`: `lumen.http`, curl and Mbed TLS, with
     `cacert.pem` beside `lumen.xex`. Certificates are checked against the console's clock: if the first fails
     naming a certificate's date, check the clock in the console's settings.
9. **Fetching covers.** Once step 8's HTTPS checks pass, the covers plugin fetches the missing covers by itself a few
   seconds after start (a notification says how many came), and names retail games that showed their folder's name;
   the covers show on the games as they come. The log has a `[covers] <title ID> <name> fetched cover <n>` or
   `not fetched <why>` line for each, a `named` line for each game named, then `covers: <n> fetched, <m> without one`.
   "Fetch covers" in Menu > Games does the same on a page; with nothing left to fetch, it says so.
10. **How it runs.** Every 30 s the log has a `frames:` line: frame and update times, memory, textures and draws.
   Leave Lumen on the games as a list for a minute, then as covers for a minute, scrolling, so the log has both.
   A frame of about 16.7 ms is 60 frames a second; "draws skipped" should stay 0.
11. **Starting again.** Start Lumen a second time. The log should say `library: <n> games from lumen.db` instead of
    scanning, and the games should look the same as before. Then Scan for games, in Menu > Games, scans again: the time in
    `games scanned in` should now be much shorter than the first scan's, as unchanged `.xex` files aren't read again.
12. **Exit, and a hard power-off.** "Exit to the Xbox dashboard" ends Lumen. With DashLaunch's default set to Lumen,
    it may come straight back to Lumen; note what happens. Then, with Lumen on screen right after Scan for games
    in Settings, switch the console off at the power button, start Lumen again, and check the log has no `db:` lines
    (or, if it does, that it set `lumen.db` aside and scanned again).
13. **The Guide.** Press the Guide button on the games, during a copy in Files, and in the text editor: the Guide
    should show over Lumen, which keeps drawing under it, and the controller shouldn't move Lumen while it's open.
    The first opening may hold a frame up for a couple of seconds. Close it and carry on. Then open it once more and
    leave through its Xbox Home: Lumen should end cleanly, back to the dashboard. If a plugin starts a game while the
    Guide is open, the log says `launch: ..., once the Guide closes`, and the game starts only after it's closed.
14. **A game disc.** Put an Xbox 360 game disc in: within a few seconds a notification says `Disc: <name>` (or "Xbox
    360 disc" when the title isn't known yet), the game comes first in the games, highlighted amber rather than teal,
    and System's Disc drive row gives its title ID. Choose it: the game should start from the disc. Take it out: "The
    disc is out". Try an original Xbox disc too, which should give its name, and a DVD or data disc ("isn't a game").
    Send the log's `disc:` and `launch:` lines, and say how long the disc took to show.
15. **Game Share.** Needs a second console running Lumen, or a PC running `lgsd` (docs/GAMESHARE.md), on the LAN.
    Turn Game Share on (Menu > Game Share, its first row): the log says `gameshare: sharing <n> game folder(s) as <name>; downloads to
    <folder>, packages to hdd:\Content\0000000000000000`, then `sharing <n> game(s) from <n> folder(s); <n> id(s)
    worked out, <n> kept from before (of <n> known)` and `control API on ...`. The first time, every game's id is worked out, and a
    toast says "Game Share is starting up" until it's done; the next start keeps them all. "My shared games" should list your folder games and your Games on Demand, arcade and original
    Xbox games by name, without DLC or title updates.
    Its page should name this console, "Consoles on the network" list the others, and the log say
    `gameshare: peer <name> joined`; "Games on the network" lists what they share. Download a small game: the progress
    page counts up, and once it's done a notification says `<name> downloaded` and the game is in the games. Download
    a Games on Demand game too: it should land in `hdd:\Content\0000000000000000\<title ID>\00007000`, show in the
    games at once, and start. Then
    start a game during a download: Lumen asks first, and on the second time the log has `gameshare: download stopped
    at <n> of <n> chunks` and `gameshare: stopped` before the launch, and the other console's log `peer <name> left`.
    Back in Lumen the log says `gameshare: carrying on with 1 download` and `carrying on: <n> of <n> chunks had come
    before`, and the download goes on from there. Choose a second game during a download: its page offers **Download
    next**, the Download page lists it, and it starts when the first is done. On the Game Share page, Name and Downloads to (while it's on)
    Share downloads to (while it's on) change what the other console's Consoles on the network shows and where the next
    folder game goes. With the other console off, On the network says no other console can be seen. What to send if it
    goes wrong:
    - The page stays on "Game Share is waiting for the network": the console has no address yet.
    - "its ports wouldn't open": another program has 49700-49702; set `gameshare_port`.
    - Nothing on the network while the other console runs Game Share: broadcasts may be dropped; add a
      `gameshare_peer = <its address>` line on each.
    - "Game Share isn't answering": the plugin can't reach the node over loopback; netcheck's `TCP loopback round
      trip` (step 8) should say the same.
    Send the `gameshare:` lines, and the speed the download page showed (the 360's 100 Mbit port caps it near 11 MB/s).
    Net Disc: with an ISO in a game folder, the log says `gameshare: net disc: serving 1 ISO(s) on tcp 4323`. A
    console with NetISO.xex or NetDisc360 pointed at this console's address should list and play it while this one
    stays in Lumen. Send the `net disc:` lines, and how fast the game loaded.
16. **Music.** Copy an album or two to `hdd:\Music` (a folder of MP3, FLAC or OGG files each; docs/MUSIC.md), and
    press Back on the games (or choose Music in the Menu): the albums are listed, and the log says `music: <n> albums in <m> folders, in <t> ms`.
    Tagged albums show their tags' names, and their art beside them (a `cover.jpg` in the folder, or the picture in
    the tracks' tags once the album's page has opened: `music: <album>'s picture, from <file>'s tags`); an album's
    page logs `music: <album>'s <n> tracks' tags read in <t> ms`, which says what reading tags costs on the console.
    Music folders, last on the Music page, should list `hdd:\Music` and add a folder through the browser.
    Play one: it should be heard from the front speakers within a moment, and Now Playing's time counts up. Try A
    (pause, and again), RB and LB, Right and Left, X and Y, then B back to the games while it plays: it should play
    on without stutters while Lumen draws. Start a game while it plays: the log says `music: stopped, as a game
    starts`. On Now Playing the visualizer should move with the music; try each preset (Up, Down), and leave it on
    Now Playing for a minute so the log's `frames:` line shows what it costs. Send the `music:` and `audio:` lines,
    and say whether the sound ever stuttered, and on which format.
17. **A music CD.** Watch the log as you go: each `cd: the TOC request gave <status>, tracks <first> to <last>` line
    is what the drive answered. With no disc, then with a game disc, then with a music CD in: within a few seconds a
    notification says `Music CD: <n> tracks, in Music`, and Music shows it first. Play it.
    - No notification, and the TOC line's status is negative: the kernel doesn't take Windows' TOC request (0x24000)
      as it is. Send the status.
    - Listed, but silent, or a `cd: reading sector <n> failed, <status>` line: the raw read (0x2403E) isn't taken, or
      wants its buffer otherwise. Send the line.
    - Loud hiss in place of music: the samples come byte-swapped. Say so.
    With the network up, the CD's album and artist should replace "Music CD" within a few seconds, its cover the
    picture of a CD, and its tracks be named (the cdinfo plugin, from MusicBrainz). Then take the CD out while it
    plays: the music stops. Send the `cd:`, `disc:`, `music:` and `[cdinfo]` lines.
18. **FTP.** (docs/FTP.md) Menu > Settings > FTP server, On: the log says `ftp: listening on ftp://<address>:21`, and
    Settings shows the address and the login (xbox, xbox). From a PC on the LAN, `ftp <address>` or FileZilla: a
    notification says `FTP: <PC's address> logged in`, and `/hdd`, `/usb0` and the other drives that are there list.
    - Copy a few MB up to `/hdd/Games/ftptest` and back, and compare: the log has `ftp: ... received ...` with the
      speed (the 100 Mbit port allows about 10 MB/s); then a game of a few GB, which should hold that speed to the end.
    - Rename it, delete it, make and remove a folder. A name over 42 characters, or with a `?`, is refused (FATX).
    - Copy a USB drive's file, and a file onto `/usb0` if one's there.
    - Start a game during a copy: Lumen asks first, and on the second time the copy is cut and the log has
      `ftp: stopped` before the launch.
    - Change the user and password on Settings: the next login needs them. Try a wrong one: the log says
      `gave a wrong login`.
    - If a client connects but listings hang: active-mode clients need `getpeername`, and passive ones a port the
      system gives; send the `ftp:` lines and the client's own log.
19. **Photos.** (docs/PHOTOS.md) Copy some pictures to `hdd:\Photos` (over FTP, or a USB drive's `\Photos`): some phone or
    camera JPEGs of 5 to 12 megapixels, one held upright and one on its side, and a PNG. Menu > Photos lists them; A
    opens one. The caption shows the name, its place, its size in pixels, the date and the camera; left and right (or
    LB and RB) change picture.
    - The log has a `photos: <path>: <w>x<h> shown at <w>x<h>, orientation <n> (read, decode, resize, turn ms)` line for
      each picture made: **send them**, as they say what a 12 megapixel JPEG costs the console (stb_image has no vector
      speed-up there). If a picture takes many seconds, say how big it was.
    - A `slow frame: drawing took <n> ms` line with `lumen:photo/<n>` as the slowest image says what showing a picture
      costs the main thread (the texture is converted pixel by pixel there): send it with the picture's size.
    - A photo taken on its side shows upright. Hold right: the pictures should go by without the screen freezing.
    - A picture from a USB drive: how long it takes to appear.
    - **Slideshow:** Y starts it, a new picture every 5 s, each fading in over the last; X changes the interval (3, 5,
      10, 30 s; it's saved as `photo_interval` in lumen.ini); B stops it. Is the fade smooth, or does it stutter? The
      log's `slow frame: drawing took` lines would say.
    - A very big one (over 40 megapixels) says "can't show it: ... is bigger than it can show".

## Known gaps

- Retail games' `.xex` files are encrypted, so they show their title IDs but are named after their folders.
- Starting a package through XAM's export 0x257 hasn't been tried on a console yet (step 6), nor reading or starting
  a game disc (step 14).
- Fetching covers on the console (step 9) is untried there; `tools/fetch_covers.py` does the same on a PC
  (docs/UI.md, "Covers").

## To do on the console later

- **Whether the disc tray is open.** Lumen tells a disc from no disc, but not an open tray from an empty one: the SMC
  knows, and it waits on the same `HalSendSMCMessage` as the temperatures below. Once that's there, System's Disc
  drive row can say "tray open", and the disc can show as soon as the tray closes.

- **Temperatures and the console's model, on the System page.** They come from the SMC, through the kernel's
  `HalSendSMCMessage`, which xsdk doesn't import yet, so for now System says "not available". To do:
  1. In xsdk: add `HalSendSMCMessage` to `imports/imports.txt` (its ordinal from Xenia's `xboxkrnl_table.inc`) and
     declare it in `include/xsdk/kernel.h`.
  2. On the console: find which SMC messages give the CPU, GPU, memory and board temperatures, and the model
     (Xenon, Zephyr, Falcon, Jasper, Trinity, Corona), and check the values against another dashboard's.
  3. In Lumen: fill in `lm_temperatures` in `src/xbox/platform.c`; the System page already shows what it returns.
     Add the model as a System row too.
