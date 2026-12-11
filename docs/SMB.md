# SMB: a plan (not built yet)

Status: **planned, saved for later** (2026-12-11). Nothing here is written; this is the plan, and what it rests on.

The aim: Lumen reaching a PC's or NAS's shared folders (a client), and, if a first test shows it's workable, showing
the console's drives to a PC as a share (a server), both with
[libsmb2](https://github.com/sahlberg/libsmb2), which speaks SMB2 and SMB3. **SMB1 is out of this plan**: libsmb2 has no
SMB1, modern Windows and Samba have turned it off, and a client or server for it would be separate code (the notes at the
end).

## Why, and why this way

- **A client** copies games, covers and music from a NAS or PC to the console without a USB drive, and later plays music
  from a share. A game can't be played from a share: it has to be on a drive the console sees itself (that is Net Disc's
  job, paused: docs/research.md).
- **A server** gives Explorer, Finder and Linux file managers the console's drives as a mapped drive. FTP (docs/FTP.md)
  already copies files, so the gain is convenience, and it's the risky half.
- **Why SMB2/3:** Windows 10 and 11 don't install SMB1, guest logons are off for SMB2/3 by default, and Windows 11 24H2
  requires signing by default, so a server for modern Windows needs a real login (NTLM) and signed messages.
  Samba 4.11 and later switch SMB1 off in the server too. The old way (ConnectX, an SMB1 client) needs SMB1 turned on at
  the PC, which Microsoft calls unsafe.
- **Why libsmb2:** SMB 2.02 to 3.1.1, NTLM login, signing and encryption built in, its own AES, MD4, MD5, SHA and HMAC
  (no OpenSSL), synchronous and asynchronous APIs, and ports to many consoles (Switch, Vita, PS2, PS3, Wii, and Xbox and
  Xbox 360 builds on Microsoft's old SDK, so not xsdk). It describes itself as a client/server library, with a
  synchronous example server (`examples/smb2-server-sync.c`).

## What it rests on, and what's unverified

From libsmb2's README and file listing (read through a helper, partly from a summary, so check it against the source
before relying on it) and from Microsoft's and Samba's documents:

| | |
| --- | --- |
| Licence | LGPL-2.1 for the client library. The README doesn't say whether the server code is covered, and the bundled crypto files may carry their own notices: read `COPYING` and each file's header first |
| Crypto | Its own, so nothing from mbedTLS is needed. Lumen's mbedTLS build has MD5, SHA-1, AES, CCM, CMAC and HMAC but **no MD4** (the NT password hash needs it): libsmb2 brings its own `md4c.c` |
| Random numbers | It falls back to a weak generator on the Xbox 360, and `smb2_init_context` fails without one unless a provider is set with `smb2_set_random_provider`. Lumen already builds mbedTLS's random generator for HTTPS: use it |
| Server | A callback framework: you write the file operations, it does the protocol. NTLM only (no Kerberos). Synchronous server example only; an asynchronous one needs our own main loop. How complete it is for Explorer's many queries, and whether its signing satisfies Windows 11 24H2, are **unknown** |
| Sockets on xsdk | Plain BSD sockets, but XAM refuses `SO_ERROR` (xsdk docs/GUIDE.md, "Sockets"): if libsmb2 checks a connect's result that way it needs a patch. 32 TCP sockets by default; `poll` takes 64 |
| Names | A server's name is looked up through XAM's DNS; NetBIOS names aren't. So a share is added by address (or a DNS name), as the FTP server is reached |

## The plan, in order

Each step ends in something that works and is tested, so it can stop there.

### 0. A test on the PC, with no console

Decides the server half cheaply.
- Build libsmb2 on this PC (CMake) with its example server and client.
- **Server test:** run `smb2-server-sync`, connect with `smbclient` (Samba 4.25, installed here) with a login, over
  SMB2 and SMB3, listing and reading a file. Then the same from Windows 11 (needs your PC): does it accept the login and
  the signing, and does Explorer list the share?
- **Client test:** against a Samba or impacket server (neither is installed here: `pacman -S samba` needs your
  password; impacket is a `pip install`).
- **Reads to settle:** the licence files, how the library connects and resolves names (the `SO_ERROR` question), and what
  the server example leaves unwritten.
- **Result:** go or no-go for the server; a go for the client unless something surprising turns up.

### 1. libsmb2 on xsdk (the client's foundation)

- Vendor it in `third_party/libsmb2/` as the other libraries are, with a small platform header for xsdk; compile it with
  the console's compiler and check big-endian (its `portable-endian.h`, and the existing Xbox 360 port, say it's been done).
- A random provider from mbedTLS; patch the connect check if step 0 found the `SO_ERROR` problem.
- A check title or a `lumen_host`-only test that connects, lists, reads and writes a file against a server on the PC.
- Add its notice to `THIRD_PARTY_NOTICES.md`. Lumen is MIT and libsmb2's client is LGPL-2.1: it's linked statically into
  `lumen.xex`, so the LGPL's relinking terms matter. Lumen's source and the vendored library are both available to
  rebuild it, which is the usual way homebrew meets that; **settle it when reading `COPYING`**.

### 2. The client in Lumen: browse and copy

- `src/core/lm_smb.c`: a thread for each connection, using libsmb2's synchronous calls (as Game Share and FTP have
  threads), with an API the pages call and poll: connect, list a folder, stat, read at an offset, and later write, make a
  folder, delete, rename. Errors come back as text for the page.
- **A remote-file source for the copy code.** `lm_fileops.c`'s `copy_file` reads with `fopen`; it takes a source that's
  either a local path or a share's file, so Files' copy and move work from a share to a drive, with its progress page.
  About 17 file-system calls live in that file.
- **Pages** (Menu > Files, beside the drives): Network shares, listing the ones saved, with **Add a share**. Adding asks
  for the server (an address or a DNS name), the share, the user and the password, with the on-screen keyboard, one after
  another. A share opens as a Files-like page (A opens a folder, X marks, Y offers Copy to here), and its files copy into
  the folder open on the other side.
- **Where the shares are kept:** `lumen.ini` lines (`smb_share = <name> | <server> | <share> | <user>`), written as
  Game folders are, and the password beside them in plain text like FTP's (or asked for each time: **decide**). Nothing
  held in two places.
- **Tests:** against a Samba or impacket server on the PC: listing, copying a file of several MB byte for byte, a wrong
  password, a share that isn't there, a server that goes away mid-copy, and a game started during a copy (stop and ask,
  as FTP does).

### 3. Music from a share

The decoders open files by name in four places (`lm_decoder.c`: `drmp3_init_file`, `drflac_open_file`,
`drwav_init_file`, `stb_vorbis_open_filename`). dr_libs also open through read and seek callbacks, which a share can
feed through `lm_smb`; stb_vorbis wants a whole file in memory or a `FILE`, so Ogg from a share is read into memory
first (fine for a track). The Music folders page then takes a share as a folder, and tags (`lm_tags.c`, 21 file calls)
read through the same source.

### 4. The server, if step 0 said go

- Share the code with FTP: its path rules (the drives as `/hdd`, `/usb0`... and a PC's Lumen folder, `..` and drive names
  kept inside) become a small shared module, so the two servers can't differ.
- `src/core/lm_smbd.c`: libsmb2's server with handlers for connect, open and create, close, read, write, list, file and
  folder information, rename, delete and the information queries Explorer makes. One login, set on Settings as FTP's is
  (the rows beside FTP's: SMB server On or Off, user, password), port 445, off until turned on, stopped before a game
  starts and asking first during a transfer, exactly as FTP does.
- Without the share-listing RPC service, Explorer can't browse the console's name: a share is reached as
  `\\<address>\hdd`. Adding that service, and a name reply so `\\XBOX360` resolves, are later options.
- **Tests:** `smbclient` against it on the PC (login, list, put, get, rename, delete, a path trying to leave the root, a
  wrong password), as `tests/ftp_client.py` does for FTP, and Windows 11 by hand.

### Not in the plan

- **SMB1,** in either direction. If an old peer needs it, it's separate work: a client from libdsm (a small read-only
  SMB1 client, LGPL) or ours, and a server of ours. Microsoft plans to remove SMB1 from Windows entirely, and Samba has
  switched it off by default.
- **Kerberos, SMB over QUIC, SMB Direct.**
- **Playing a game from a share:** that waits on Net Disc's virtual disc drive.

## Risks

- **The server is the large unknown** (step 0 exists to find out): libsmb2's server may be too thin for Windows 11's
  signing and Explorer's requests, and writing our own would be a few thousand lines.
- **xsdk's sockets** (the `SO_ERROR` refusal, 32 TCP sockets, and Game Share and FTP sharing them) may need a patch or a
  limit.
- **Speed:** the 100 Mbit port limits any copy to about 10 MB/s. libsmb2's read size and the console's CPU should allow
  it; measure on the console.
- **Plain-text passwords** in `lumen.ini`, as with FTP: for a home network.
- **Licence:** settle the LGPL points before vendoring.

## Notes: what SMB1 would be

For reference, from the research (2026-12-11): an SMB1 client could be libdsm or ours, about 2,000 to 3,000 lines of our
own; a server of ours, about 3,000 to 4,000 lines, plus NetBIOS name replies and a share-listing RPC service for old
Explorer. Lumen's mbedTLS has DES, MD5, SHA-1 and HMAC but no MD4. Windows 10 and 11 don't install SMB1; Samba 4.11 and
later need `server min protocol = NT1`. The one thing XBMC4Xbox's SMB client (SMB1, on the original Xbox) shows is that
a small SMB1 client has run on console hardware.
