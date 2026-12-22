# FTP server

Lumen can serve the console's drives over FTP, so games, covers, music and plugins can be copied to and from a PC
without a USB drive. It runs while Lumen does, and only then: starting a game ends it, as it does Game Share.

## Using it

1. **Menu > Settings > FTP server**, On. The rows under it say where to connect and how to log in:
   - **FTP address**, `ftp://192.168.1.184:21` (the console's own address), or why it isn't listening yet ("waiting for
     the network").
   - **FTP user** and **FTP password**, `xbox` and `xbox` until changed. A on one asks for the new one with the
     keyboard; 1 to 32 characters, no spaces. Change them: the login is plain text and the server is for a home network
     you trust, as Game Share is.
2. On a PC, connect with any FTP client: FileZilla, WinSCP, `ftp` on the command line, Windows Explorer's
   `ftp://xbox:xbox@192.168.1.184/`, a phone's file manager. A notification says `FTP: <address> logged in`.
3. On the original Xbox the root is its partitions instead: `/C`, `/E`, `/G`, `/X`, `/Y`, `/Z` (those formatted), `/E/Games`
   being `E:\Games`.
   On the Xbox 360 the root is the list of drives: `/hdd`, `/usb0`, `/usb1`, `/usb2` and `/dvd` (those that are there show). The same
   paths as Lumen's own: `/hdd/Games/Halo` is `hdd:\Games\Halo`, and `/hdd/Content/0000000000000000` is where the
   console keeps Games on Demand and arcade games.
4. Starting a game while a file is being copied asks first ("a file is being copied over FTP. Start it again to stop
   the copy"); otherwise the server stops, closing every connection, and starts again when Lumen does.

A copy to the hard drive over the console's 100 Mbit port goes at about 10 MB/s. A game copied this way is found by
Lumen's next scan (Menu > Games > Scan for games) when it's in a game folder, as a game copied by a USB drive is.

## What it does

Up to three clients at once, as clients such as FileZilla open several connections; a fourth is told "too many
connections". Passive mode (PASV, EPSV) and active mode (PORT), the second only to the address the control connection
came from. The commands:

| | |
| --- | --- |
| Logging in | `USER`, `PASS`, `QUIT`, `NOOP`; three wrong passwords end the connection (each takes a second) |
| Looking | `PWD`, `CWD`, `CDUP`, `LIST`, `NLST`, `MLSD`, `SIZE`, `MDTM`, `STAT`, `SYST`, `FEAT`, `OPTS UTF8 ON` |
| Transferring | `RETR`, `STOR`, `APPE`, `REST` (resuming an upload or a download), `TYPE` (everything is sent as it is) |
| Changing | `DELE`, `MKD`, `RMD`, `RNFR` and `RNTO`, `SITE CHMOD` (taken, and nothing done) |

Names are as the drives hold them, so FATX's rules hold: 42 characters at most, none of `? * : / \ " < > |`, a file
under 4 GiB, no difference between capitals and small letters. A rename over a file that's there is refused, as the
drives refuse it; a folder with files in can't be removed (`RMD` takes an empty one). Paths that try to leave the root
(`..`, a backslash, a drive's name in a name) stay in it or are refused.

Every login, transfer, deletion and failed login is a line of the log (`ftp: 192.168.1.5 received /hdd/Games/x
(7838695424 bytes, 702000 ms, 11 KB/s)`).

## Settings

`lumen.ini` (lumen.ini.example has each, commented):

| Line | |
| --- | --- |
| `ftp = on` | the server on; Menu > Settings sets it |
| `ftp_port = <port>` | the control port, 21 unless set |
| `ftp_user = <user>` | the login, `xbox` unless set; Menu > Settings > FTP user sets it |
| `ftp_password = <password>` | the password, `xbox` unless set; plain text; Menu > Settings > FTP password sets it |

## On a PC

`lumen_host` and `lumen_sdl` serve Lumen's own folder as the root, rather than the drives, so the server can be tried
(and tested) without a console. Port 21 is the superuser's on Linux: set `ftp_port` to a higher one.

## How it's built

| Part | Where |
| --- | --- |
| The server: a thread accepting connections and one for each client, plain POSIX sockets and files | `src/core/lm_ftp.c` |
| The setting, its rows and the login's typing, the notification on a login | `src/core/lm_settings.c` |
| Starting and stopping it, with the game launch's confirmation | `src/core/lm_app.c` |
| The tests: Python's `ftplib` against the server, a transfer held open, starting a game | `tests/ftp_client.py`, `tests/ftp_slow.py`, `tests/run_host.sh` (the `ftp` part) |

Each client's thread waits on its sockets in 200 ms slices, so a stop (a game starting) is seen at once and cuts any
transfer; the main thread never waits on one. A transfer moves 64 KB at a time with `TCP_NODELAY` and 256 KB socket
buffers. A transfer that moves nothing for 30 seconds, and a client idle for 10 minutes, are let go.

## Not here yet

- **FTPS** (TLS) and **SFTP**. The login crosses the LAN in the clear, as Game Share's traffic does.
- **More than one login**, and read-only folders.
- **`TYPE A`'s line-end conversion:** text files are sent as they are.
- **Passive ports in a range**, for a router in between: the system's own port is used (50000 to 50099 if it won't
  give one), which suits a LAN.
