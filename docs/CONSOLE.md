# Lumen on the console

## What you need

An RGH or JTAG Xbox 360 with DashLaunch, and a way to copy files to it (FTP or a USB drive).

## Install

1. Build `build/xbox/dist/Lumen` (docs/BUILDING.md), or take a release.
2. Copy the whole `Lumen` folder to the console, for example to `Hdd:\Lumen\`. It holds `lumen.xex`, `lib\`,
   `plugins\` and `lumen.ini.example`.
3. Optionally copy `lumen.ini.example` to `lumen.ini` and list your game folders. Without it, Lumen looks in
   `hdd:\Games`, `hdd:\Apps`, `usb0:\Games` and `usb1:\Games`. Each folder in those holding a `default.xex` is a game.
4. Launch `lumen.xex` from your current dashboard to try it.
5. To boot into it, set DashLaunch's default to it in `launch.ini`, **only once it works when launched by hand**:

   ```ini
   [Paths]
   Default = Hdd:\Lumen\lumen.xex
   ```

To go back, remove that line (over FTP if need be) and reboot.

## Controls

| Button | |
| --- | --- |
| D-pad or left stick | move |
| LB, RB (or left, right) | a page up or down |
| A | choose |
| B | back |
| Y (on Games) | scan the game folders again |

## First run: what to check

Lumen writes `lumen.log` beside `lumen.xex`. Send it back after a run. Each step below gives what the log or the
screen should show.

1. **It starts.** The screen shows "Lumen" at the top left, a clock, and the home menu: Games, Hello, Network check,
   Plugins, System, Exit. The log starts with `lumen 0.1.0 on xbox360, from game:\`, then `display 1280x720` and
   `lua: Lua 5.4.7 ready`.
   - Black screen and no log: the `.xex` didn't start. Black screen with a log: the log's last line says where it
     stopped.
2. **Drawing.** The selected row has a teal bar behind it, and the rule under the title is a thin line. Blocky or
   missing bars mean the font's full-block glyph doesn't fill its cell as assumed; say what you see.
3. **The controller.** Up, down and A move and choose. B goes back. Holding down repeats.
4. **The library.** `library: hdd:\Games: <n> games` for each folder. Games lists them by name.
5. **Launching.** Choose a game: it starts. Afterwards the console returns to your dashboard.
6. **Plugins.** `plugin hello: loaded` and `plugin netcheck: loaded`. Hello shows a clock that ticks each second.
7. **Sockets.** netcheck logs `PASS:`/`FAIL:` lines a few seconds after start, then `checks: <n> passed, <m> failed`.
   "Network check" on the home menu shows the same. These say what XAM's sockets do for a title:
   - `UDP broadcast send`: broadcasts leave the console (Game Share's discovery needs this).
   - `TCP loopback round trip`: 127.0.0.1 works inside the console.
   - `TCP on the LAN address round trip`: a title can listen and be connected to.
   - `DNS example.com`: name lookups work (needs internet).
8. **Exit.** "Exit to the Xbox dashboard" ends Lumen. With DashLaunch's default set to Lumen, it may come straight
   back to Lumen; note what happens.

## Known gaps in milestone 1

- Games are named after their folders; names, icons and cover art come in milestone 2.
- Only extracted games (a folder with `default.xex`); Games on Demand and arcade packages come in milestone 2.
- The look is plain: xsdk's bitmap font, bars drawn with it. Milestone 2 moves to RmlUi. `lumen_trial.xex`, in the
  same folder, is the trial of it: docs/RMLUI_TRIAL.md says how to run it and what to send back.
