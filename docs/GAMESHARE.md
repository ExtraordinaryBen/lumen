# Game Share

Game Share shares games between the consoles on a LAN that are running Lumen. Each console finds the others, lists
their games, and downloads a game from every console that has it at once.

It runs only while Lumen does. Starting a game ends Lumen, which stops Game Share first, telling the other consoles this
one is going: nothing is shared or downloaded during play, so games run as fast as they would without it.

## Using it

1. Turn **Game Share** on in Settings (Start on the games). It's off until then, as the protocol is unauthenticated:
   it's for a home network you trust.
2. Choose **Game Share** at the top of Settings, the bundled gameshare plugin's page:
   - **Games on the network**: the games other consoles share that this one hasn't got, with their sizes and how many
     consoles have each. Choose one, then **Download to this console**.
   - The download's page shows how far it's got, its speed, the time left and how many consoles are sending.
     **Stop download** stops it and deletes what had come. Backing out leaves it running.
   - When it's done, a notification says so. If the shared folder is one of System > Game folders, the games are
     scanned again and the game is there at once; if not, the notification says to add it.
   - **Consoles on the network**, **My shared games**, and **Rescan my shared games** for games put in the shared
     folder by hand.
3. Starting a game during a download stops the download, so Lumen asks first: the game starts if it's chosen again
   within 5 seconds. A stopped download starts again from the beginning.

## Settings

`lumen.ini` (lumen.ini.example has each, commented):

| Line | |
| --- | --- |
| `gameshare = on` | Game Share on; the Settings page sets it |
| `gameshare_name = <name>` | how the other consoles see this one: "Xbox 360 (<the last number of its address>)" unless set |
| `gameshare_folder = <folder>` | the shared folder, each folder in it a game, where downloads go: the first game folder unless set (`hdd:\Games` by default on the console) |
| `gameshare_port = <port>` | discovery on UDP `<port>`, transfers on TCP `<port>` + 1, the control API on `<port>` + 2, loopback only; 49700 unless set |
| `gameshare_peer = <address>[:<port>]` | a console announced to directly as well as by broadcast, for a LAN that drops broadcasts; up to 8 |
| `gameshare_broadcast = <address>` | where announcements go, 255.255.255.255 unless set (the tests keep them on loopback) |

FATX limits what can be shared: files below 4 GiB, names of 42 characters at most. Games that came from a FATX drive
already fit.

## How it's built

| Part | Where |
| --- | --- |
| The node: discovery, transfers, the control API | `src/gameshare/` ([gameshare/PROTOCOL.md](gameshare/PROTOCOL.md)) |
| Its operating system layer, POSIX sockets and files (a PC's, and xsdk's on the console) | `src/gameshare/ags_plat_posix.c` |
| Running it in Lumen: a thread of its own, the settings, stopping before a launch | `src/core/lm_gameshare.c` |
| The UI, a Lua plugin driving the control API | `plugins/gameshare/` ([gameshare/API.md](gameshare/API.md)) |
| `agsd`, the node from the command line, and the tests | `tests/gameshare/` |

The node steps on its thread every 100 ms at most, so Lumen's frames never wait on it. Plugins reach it through
`lumen.gameshare()` (docs/PLUGINS.md), which gives the control API's address, `http://127.0.0.1:49702` by default, and
whether the node is running yet: on the console it waits for the network first.

`agsd` on a PC is another console as far as Game Share is concerned, so a PC can share games with a console:
`build/host/gameshare/agsd --name pc --share ~/games`.
