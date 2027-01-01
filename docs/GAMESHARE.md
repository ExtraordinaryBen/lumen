# Game Share

Game Share shares games between the consoles on a LAN that are running Lumen. Each console finds the others, lists
their games, and downloads a game from every console that has it at once.

It runs only while Lumen does. Starting a game ends Lumen, which stops Game Share first, telling the other consoles this
one is going: nothing is shared or downloaded during play, so games run as fast as they would without it.

## Using it

1. Turn **Game Share** on: Start on the games opens the Menu, and **Game Share** there opens its page, whose first row
   turns it on. It's off until then, as the protocol is unauthenticated: it's for a home network you trust.
2. While it's on, the same page has the bundled gameshare plugin's pages, then this console's name and where it
   downloads to:
   - **Games on the network**: the games other consoles share that this one hasn't got, with their sizes and how many
     consoles have each. Choose one, then **Download to this console**.
   - The download's page shows how far it's got, its speed, the time left and how many consoles are sending.
     **Stop download**, once you've said so, stops it and deletes what had come. Backing out leaves it running.
   - A game chosen while a download runs offers **Download next**: it waits its turn behind it, and starts by itself
     when the one before ends. The Download page lists those waiting after the download, in turn; A on one takes it
     out of the queue. Up to 32 wait.
   - While it runs, it's on the games too, after the disc, with its progress, and the header shows it on every page.
     A on it opens a Download page with the same, and **Stop download**.
   - When it's done, however it was started, the games are scanned again and a notification says so: the game is
     there at once when where it went is one of Menu > Games > Game folders; if not, the notification says which to add.
     A download that fails says why.
   - **Consoles on the network**, **My shared games**, and **Scan my shared games** for games put in the game
     folders by hand.

3. Or browse them on the main screen: **On the network**, a category of the games after every kind (LB and RB) while
   Game Share runs, lists
   what the other consoles share that this one hasn't got, by title: by their covers when this console has fetched them
   (the covers plugin fetches the network's too), with their size, kind and how many consoles share each. A game this
   console has, the same files or the same title, isn't listed. A game whose console has gone stays a minute, greyed.
   A on one opens its page: its size, kind, title ID and consoles, and **Download to this console**, which says how
   much space there is, or that there isn't enough, before it starts (**Download next** while one runs). With nothing
   to list it says why: no other console can be seen (Game Share off on them, or a PC's firewall in the way, below),
   or they share only games this console has.
4. Starting a game during a download pauses it, so Lumen asks first: the game starts if it's chosen again within 5
   seconds. Back in Lumen, the download carries on from where it got to, and those waiting after it: `lumen.db` keeps
   the downloads still to do (its `downloads` table), and a note beside the download's partial folder
   (`.<id>.progress`, beside `.<id>.partial`) the chunks that had come. The same goes for Lumen restarting, or Game
   Share starting again when its settings or the game folders change. Only **Stop download** deletes what had come.
   A download no console is sharing (one that's off) goes to the back of the queue after 20 seconds of looking, so
   one that a console shares goes first.
5. **Name** and **Downloads to**, on the Game Share page while it's on, set how the other
   consoles see this one (typed with the keyboard) and where downloaded folder games go (the first game folder, or
   one of the game folders, which are shared and on the games). Game Share starts again with them at once.

## What's shared

Every game folder (Menu > Games > Game folders) is shared, the games in it found as the games list finds them, and named as
it names them: "Halo 3", not a title ID or a folder's name. A game added since the last scan is named by its package's
header, or by its folder.

- **Folder games**, a folder holding a `default.xex`, or an original Xbox game's `default.xbe`: the whole folder. A download goes into the download folder,
  `gameshare_folder`, or the first game folder that's there, in a folder named after the game.
- **Games on Demand, arcade and original Xbox games**, content packages kept as `<title ID>\<type>\<file>` with
  their `.data` folders (in `Content\0000000000000000` on the console): the game's `<title ID>\00007000`,
  `000D0000` or `00005000` folder, every disc of a multi-disc game with it. The
  title's DLC, title updates and saves stay where they are. A download goes into the console's
  `hdd:\Content\0000000000000000\<title ID>\<type>`, where the console keeps packages, beside anything of the title's
  that's there already; a console that has that folder already isn't sent another.

Each console says what it runs on, and is offered only what it can start. An Xbox 360 is offered every game, original Xbox
games included. An original Xbox is offered original Xbox games in folders alone: not Xbox 360 games, nor original Xbox
games as packages, which are in the 360's own format. A PC running lgsd is offered everything. **Consoles on the network**
says what each is. A console with an older Lumen doesn't say, and the original Xbox games it shares aren't
offered to an original Xbox until it's updated.

An original Xbox game kept as a package on an Xbox 360 or a PC is offered to an original Xbox as the folder of files on the disc inside,
read out of the package as they're sent. The first time, the console reads through each package to tell it from others, one at a
time while nothing else is using Game Share, so a game can take a while to appear; after that it's remembered.

An ISO has to be extracted to be shared to both: a folder with the game's own `default.xbe` and its files.
A folder with an `.iso` and a small `default.xbe` that mounts it (Cerbios's attach) is shared too, but only starts on an
original Xbox whose BIOS mounts ISOs, never on a 360 or in xemu. `extract-xiso -x -d <folder> <game>.iso` makes the folder.
On a 360 the game also has to be one its compatibility files cover.

Up to 256 games a console. A change to the game folders starts Game Share again to share them, unless a download is
running.

Consoles know a game by its id, worked out from its files' names and sizes and the first and last 64 KB of each
(docs/gameshare/PROTOCOL.md), which means reading every file of every game: seconds on a console. Lumen keeps each
game's id in `lumen.db` (its `shared` table) with a stamp of its files' names, sizes and dates, so a start reads only
the games new or changed since, and lists the rest's files. The log says how many it worked out and how many it kept
(`sharing <n> game(s) from <n> folder(s); <n> id(s) worked out, <n> kept from before (of <n> known)`). A scan taking
over a second says so in a toast, "Game Share is starting up", until it's done ("Game Share is ready: sharing <n>
games"). When the games list changes (a scan finds games, a download is added), Game Share scans its folders again, the
same way, so it shares what the list has without starting again. Starting a game while it scans stops the scan between
games, so the game starts within about half a second.

## Covers

While Game Share runs, consoles share their covers: Lumen asks the others for the covers its games and the network's
games lack, a few at a time in the background, and answers theirs from its `covers` folder (beside `lumen.xex`, where
the covers plugin puts what it fetches). A cover that comes shows at once. Only JPEG and PNG files under 1 MiB are taken,
and a cover there is is never replaced, so covers put there by hand, and those in games' own folders, stay as they are.
A console without the internet gets covers this way, and the covers plugin, which skips titles that have a cover, fetches
less online.
lgsd shares and fills `--covers <folder>`: a PC that has fetched covers with `tools/fetch_covers.py` hands them out.

## Settings

`lumen.ini` (lumen.ini.example has each, commented):

| Line | |
| --- | --- |
| `gameshare = on` | Game Share on; Menu > Game Share sets it |
| `gameshare_name = <name>` | how the other consoles see this one: "Xbox 360 (<the last number of its address>)" unless set ("Xbox (...)" on the original); Menu > Game Share > Name sets it |
| `gameshare_folder = <folder>` | where downloaded folder games go, shared too: the first game folder that's there unless set (made if none is); Menu > Game Share > Downloads to sets it. A download running carries on into the new folder from the beginning, its partial folder left in the old one |
| `gameshare_port = <port>` | discovery on UDP `<port>`, transfers on TCP `<port>` + 1, the control API on `<port>` + 2, loopback only; 49700 unless set |
| `gameshare_peer = <address>[:<port>]` | a console announced to directly as well as by broadcast, for a LAN that drops broadcasts; up to 8 |
| `gameshare_netdisc = no` | Net Disc off (below); on with Game Share otherwise |
| `gameshare_netdisc_port = <port>` | Net Disc's port, 4323 unless set; consoles' drives ask on 4323 |
| `gameshare_broadcast = <address>` | where announcements go, 255.255.255.255 unless set (the tests keep them on loopback) |

FATX limits what can be shared: files below 4 GiB, names of 42 characters at most. Games that came from a FATX drive
already fit.

## Net Disc: serving games as discs

While Game Share runs, Lumen also serves the ISO files in the shared folders (and in folders in them, three deep) over
NetISO's protocol, on TCP 4323, to consoles whose virtual disc drive plays a game from the network as if it were in
the drive: cOz's NetISO.xex or NetDisc360 today, Lumen's own drive later (docs/research.md, "Streaming games over the
network"). A console serves only while it's in Lumen, never while it plays: starting a game ends Lumen, and Net Disc
with it. A server that's always there is `lgsd` on a PC or NAS, which serves its `--share` folder's ISOs on 4323 too
(`--netdisc-port 0` turns that off). `--folder` shares more folders, and `--content` is where content packages are
downloaded to (the share unless given). lgsd names packages and original Xbox games by their headers, and other folder games by their folders. It
scans its folders again every minute (`--rescan <seconds>`, 0 never), so games copied in while it runs are shared without
restarting it: a game a rescan finds is shared once the next finds it unchanged, so one still being copied isn't offered
half-copied, and a game whose files are as they were keeps its id without its files being read again. A PC's
firewall has to let the consoles in on UDP 49700 and TCP 49701 (and TCP 4323 for Net Disc): without them a console
lists the PC's games, as the PC's announcements go out, but a download stays at 0% with no console sending, and the
PC's `/api/peers` lists none. With firewalld, `sudo firewall-cmd --zone=<the LAN's zone> --add-port=49700/udp
--add-port=49701/tcp --add-port=4323/tcp`, then `--runtime-to-permanent` to keep it:

```bash
build/host/gameshare/lgsd --name nas --share /srv/xbox360 --folder /srv/xbox360-content
```

On a console with NetISO.xex or NetDisc360, give it the server's address (NetISO.xex.txt, or NetDisc360's server
setting) and its games are listed there. Extracted game folders and Games on Demand packages, which NetDisc360's own
server makes discs of, aren't served yet: ISOs only. The protocol and its server are in `src/gameshare/lgs_isvr.c`;
`tests/gameshare/netdisc.sh` speaks it as a drive does.

## How it's built

| Part | Where |
| --- | --- |
| The node: discovery, transfers, the control API | `src/gameshare/` ([gameshare/PROTOCOL.md](gameshare/PROTOCOL.md)) |
| Net Disc's server, NetISO's protocol | `src/gameshare/lgs_isvr.c` |
| Its operating system layer, POSIX sockets and files (a PC's, and xsdk's on the console) | `src/gameshare/lgs_plat_posix.c` |
| Running it in Lumen: a thread of its own, the settings, stopping before a launch | `src/core/lm_gameshare.c` |
| On the main screen: the download and those waiting, On the network, a game's page | `src/core/lm_netgames.c` |
| Its page in the Menu: on or off, its name and download folder | `src/core/lm_settings.c` |
| The UI, a Lua plugin driving the control API | `plugins/gameshare/` ([gameshare/API.md](gameshare/API.md)) |
| `lgsd`, the node from the command line, and the tests | `tests/gameshare/` |

The node steps on its thread every 100 ms at most, so Lumen's frames never wait on it. Plugins reach it through
`lumen.gameshare()` (docs/PLUGINS.md), which gives the control API's address, `http://127.0.0.1:49702` by default, and
whether the node is running yet: on the console it waits for the network first.

`lgsd` on a PC is another console as far as Game Share is concerned, so a PC can share games with a console:
`build/host/gameshare/lgsd --name pc --share ~/games`.

## On the original Xbox

The original Xbox build runs the same node, and is offered original Xbox games alone (above). The folders to share and the
peers are set as on the 360 (`gameshare_folder = E:\Games`). docs/BUILDING.md has how it's tested in xemu against a second
node, and how to share games from a PC to it there.

