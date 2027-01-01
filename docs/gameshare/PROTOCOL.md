# LAN Game Share protocol v5

LAN-only, unauthenticated, little-endian. Every packet starts with the same header:

| Offset | Type | Field |
| --- | --- | --- |
| 0 | `u8[4]` | magic `LGS1` |
| 4 | `u8` | version = 5 |
| 5 | `u8` | type |
| 6 | `u16` | flags |
| 8 | `u32` | total packet length, header included |
| 12 | `u64` | sender id (random, stable per run) |
| 20 | `u32` | sequence number |

No padding is inserted; fields are read/written explicitly and reserved bytes are zero.
Max UDP datagram: 65507 bytes; max TCP frame: 2 MiB.

Header flags: bit 0 `REPLY` marks a HELLO sent in answer to another HELLO. A REPLY HELLO
is never answered, which stops two peers from answering each other forever.

v5 adds covers, COVER_REQ and COVER_DATA (below). v4 added the title ID and content type to the game record, so a console shows another's games by their covers and
knows a game it has from another copy of it; the record is 104 bytes. v3 added the game record's `CONTENT` flag (below)
and up to 256 games a node, in up to 32 INVENTORY pages. A v2 node
would put a content package in a folder named after its title, so v3 doesn't talk to v2. v2 was not compatible with
v1: the game record is 96 bytes, WANT is 32 bytes, games are folders described by a MANIFEST, and the game id is
computed differently.

## Games

A game is a folder. Its files, sorted into canonical order, are concatenated into one
byte stream; chunks are fixed-size slices of that stream and may span file boundaries.

A node shares the games in each of its shared folders, found as Lumen's library finds them: a folder holding a
`default.xex`, or an original Xbox game's `default.xbe` (in any case), is a folder game, its paths relative to it; and each `<title ID>/<type>` folder of content packages
(`00007000` Games on Demand, `000D0000` arcade, `00005000` original Xbox), in a shared folder or in a folder in one, is
a content package game, its paths `<title ID>/<type>/...` (the packages and their `.data` folders; the title's DLC,
title updates and saves aren't in it). Game record flags: bit 0 `SHARED`, set on every game; bit 1 `CONTENT`, a content
package game; bit 2 `XBE`, a folder game holding a `default.xbe`; bit 3 `BOXED`, a folder game whose
files are on the disc in an original Xbox package (type `00005000`) that the node shares as well. A node that can use packages doesn't
list a `BOXED` game; an original Xbox does. Its id is that of the same files in a folder, so both serve the same download. A downloaded folder game goes into a folder of the receiver's named after its title; a content package
game into the receiver's content folder (the console's `Content\0000000000000000`) at its paths, as the console keeps
packages. A receiver rejects a `CONTENT` game whose paths aren't all in one `<title ID>/<type>` folder of a type above,
and doesn't overwrite a `<title ID>/<type>` folder it has.

- **Paths** are relative, `/`-separated, printable ASCII, at most 240 bytes. Each
  component is 1-42 characters (the FATX limit), not `.` or `..`, and contains none of
  `\ : * ? " < > |`. Receivers reject manifests that break these rules.
- **Canonical order** is ASCII case-folded byte order. FATX is case-insensitive, so two
  paths that differ only by case are a duplicate and the manifest is rejected.
- **Chunk size** is the smallest power of two from 256 KiB up that keeps the game at
  65536 chunks or fewer, capped at 1 MiB. Every seeder computes the same value from the
  total size. An 8.7 GB XGD3 image uses 256 KiB chunks (33,337 of them).
- **Game id** = first 16 bytes of SHA-256 over: `"LGSID2"`, `u32 file_count`, then for
  each file `u16 path_len`, path bytes, `u64 size`, then for each file its first and last
  64 KiB (fewer if the file is smaller; head and tail never overlap). This reads a few MB
  per game instead of hashing all of it, which matters on the console's CPU, and still
  tells apart builds whose names and sizes match.

## Discovery (UDP, port 49700)

| Type | Name | Payload |
| --- | --- | --- |
| `0x01` | HELLO | `u16 tcp_port`, `u16 caps`, `u16 system`, `u16 reserved`, `char name[32]` |
| `0x02` | INVENTORY | `u8 page`, `u8 pages`, `u16 count`, `u32 reserved`, then `count` game records |
| `0x03` | BYE | empty |

`caps` bit 0 = seeder (has games), bit 1 = leecher (wants games). `system` is what the node runs on: 1 an Xbox 360, 2 an
original Xbox, 3 a PC, 0 not said.

### Which games a node is offered

Inventories are broadcast, so every node hears of every game, and each leaves out what it can't use:

| Node | Offered |
| --- | --- |
| Xbox 360 | every game: it starts original Xbox games too, those its compatibility files cover |
| Original Xbox | folder games with `XBE` set, and nothing else: not Xbox 360 games, nor content packages, original Xbox games' among them, as those are in the 360's own format |
| PC | every game, to keep and share |

A game left out isn't listed, its cover isn't asked for, and a download of it, asked for by id or left from an earlier
run, fails. `system` and `XBE` were added within v5, in bytes older nodes send as 0 and ignore: an older node's `system` is
unknown, and the original Xbox games an older original Xbox shares come without `XBE`, so another original Xbox isn't
offered them until that one is updated.

Game record (104 bytes): `u8 id[16]`, `char title[64]`, `u64 size`, `u32 flags`, `u32 chunk_size`, `u32 title_id`,
`u32 content_type`. `title_id` is 0 when it isn't known (a folder game whose `.xex` wasn't read); `content_type` is the
package's (`0x00007000` Games on Demand, `0x000D0000` arcade, `0x00005000` original Xbox), 0 for a folder game.

- Every 5 s a node sends HELLO and its INVENTORY pages to the broadcast address and to
  any statically configured peers.
- A HELLO without the REPLY flag is answered by unicast with a REPLY HELLO and the
  INVENTORY pages, so a new node learns the network immediately.
- A peer expires 15 s after its last HELLO or INVENTORY. BYE expires it at once.
- 8 game records per INVENTORY page keeps the datagram below 1500 bytes.

## Transfer (TCP, port from HELLO)

Frames are length-prefixed by the common header. Types:

| Type | Name | Payload |
| --- | --- | --- |
| `0x10` | WANT | `u8 id[16]`, `u64 size`, `u32 chunk_size`, `u32 flags` |
| `0x11` | HAVE | `u8 id[16]`, `u64 size`, `u32 chunk_size`, `u32 chunk_count`, bitmap `ceil(count/8)` bytes |
| `0x12` | CHUNK_REQ | `u8 id[16]`, `u32 index`, `u32 reserved` |
| `0x13` | CHUNK_DATA | `u8 id[16]`, `u32 index`, `u32 data_len`, `u32 crc32`, `u32 reserved`, data |
| `0x14` | STATUS | `u8 id[16]`, `u64 received`, `u64 total`, `u32 chunks_done`, `u32 peers` |
| `0x15` | CANCEL | `u8 id[16]`, `u32 reason`, `u32 reserved` |
| `0x16` | MANIFEST | `u8 id[16]`, `u64 total`, `u32 chunk_size`, `u32 file_count`, then per file `u64 size`, `u16 path_len`, path bytes |
| `0x17` | COVER_REQ | `u32 title_id`, `u32 reserved` |
| `0x18` | COVER_DATA | `u32 title_id`, `u32 format` (0 none, 1 JPEG, 2 PNG), then the image's bytes, at most 1 MiB; none with format 0 |

CANCEL reasons: 1 = game not found, 2 = seeder I/O error.

Flow:

1. The requester finds seeders advertising the game id and opens TCP to each (at most 16),
   sending WANT.
2. Each seeder replies MANIFEST, then HAVE with its chunk bitmap (one bit per chunk). An
   unknown id gets CANCEL.
3. The requester accepts the first MANIFEST whose total and chunk size match the
   advertised record, creates the files under a hidden partial folder, and requires
   every later seeder's MANIFEST to be identical. A seeder that sends HAVE or CHUNK_DATA
   before a valid MANIFEST is disconnected.
4. Scheduling: each seeder connection has up to 4 requests in flight. When it has room it
   is given the lowest-numbered missing chunk it has.
5. The requester checks that `data_len` is exactly that chunk's length and that the CRC32
   matches, writes the data across the files it spans, and marks the chunk done.
6. A request unanswered after 5 s is requeued and **that seeder is disconnected**, so a
   hung or powered-off console cannot keep claiming the requeued chunks. A dropped
   connection requeues all of its in-flight chunks. Seeders still announcing themselves
   are reconnected every 2 s.
7. When every chunk is done the requester recomputes the game id over the written folder,
   compares it with the requested id, and only then moves the folder into the share and
   starts seeding it.
8. CANCEL ends the connection on either side.

The id covers the file list and the start and end of every file, not every byte. A
seeder whose files are corrupt in the middle would pass verification; per-chunk CRC32
only covers transport. The protocol does not authenticate peers, so it is intended for a
trusted LAN.

### Covers

A node with a covers folder asks the others for the covers it lacks, `<title ID>.jpg` or `.png`: its own games' titles
first, then the network's. Every 10 s, while no covers connection is open, it connects to one console, in turn, sends
up to 8 COVER_REQs and closes once each has its COVER_DATA (or after 20 s). A title a console had no cover for is asked
for again 3 minutes on, of the next console. A node answers COVER_REQ from its covers folder, with format 0 when it has
none. The asker keeps only covers it asked for that start as their format says (JPEG `FF D8 FF`, PNG's signature),
writes each beside its name and moves it there, and never replaces a cover it has.

## lgsd, and the tests

`tests/gameshare/lgsd.c` runs the same node as Lumen from the command line, on a PC. Every
non-hidden subdirectory of `--share` is one game; downloads are written to
`<share>/.<id>.partial/` and renamed to `<share>/<title>` once verified.

```bash
build/host/gameshare/lgsd --scan --share ./share-a     # print "<id> <size> <title>" and exit
build/host/gameshare/lgsd --name console-a --share ./share-a
build/host/gameshare/lgsd --name console-b --share ./share-b --request <id>
```

On one machine, give each instance its own `--udp-port`/`--tcp-port` and point them at
each other with `--peer 127.0.0.1:<udp-port>`; `--broadcast 127.0.0.1` keeps test traffic
off the LAN. `--throttle-ms` delays every served chunk and exists only for tests.
The control API (`API.md`) listens on `127.0.0.1:49702`; give each instance its own
`--http-port`, or `0` to disable it.

- `tests/gameshare/test_core.c` (ctest `gameshare`): the wire format, peers, manifests,
  transfers, the HTTP parser and the API's bodies.
- `tests/gameshare/discovery.sh`: two seeders and two downloaders. It kills one seeder and
  freezes another mid-transfer, then checks both downloads byte for byte.
- `tests/gameshare/systems.sh`: what an original Xbox and an Xbox 360 are each offered (`lgsd --system`), and refused.
- `tests/gameshare/api.sh`: a download, a cancel and a rescan through the control API.
- `tests/run_host.sh`: Lumen's own node and the gameshare plugin, with `lgsd` as the
  other console.
