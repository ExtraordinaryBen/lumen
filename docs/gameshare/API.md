# Control API v1

Game Share's node serves a small HTTP/1.1 JSON API, which the gameshare plugin
(`plugins/gameshare`) drives. The node in Lumen (`src/core/lm_gameshare.c`) and `lgsd`
(`tests/gameshare/lgsd.c`) serve the same API, so the plugin is tested on a PC.

- Address: `http://127.0.0.1:49702` in Lumen (`gameshare_port` + 2 in `lumen.ini`, and
  `lumen.gameshare().api` to plugins); `lgsd --http-port`, where `0` disables it. It is
  bound to loopback only, so only software on the same machine can reach it.
- One request per connection; responses carry `Connection: close` and
  `Content-Length`. No chunked bodies, no keep-alive.
- Every endpoint accepts `GET` and `POST`. `POST` is the intended form for actions;
  `GET` works too, for trying them in a browser or with curl.
- Parameters come from the query string and/or a form-encoded body
  (`application/x-www-form-urlencoded`, up to 1 KiB). JSON bodies are not parsed.
- Responses are JSON objects with a trailing newline. Errors are `{"error": "..."}`
  with status 400, 404, 405, 409, 500 or 503 (cancelling or rescanning while a download's files are being made or
  checked: try again in a moment).
- Game ids are 32 lowercase hex characters (see PROTOCOL.md). Sizes and byte counts are
  integers below 2^53, so they are exact as Lua numbers.
- Strings are ASCII: bytes outside printable ASCII are escaped as `\u00XX`.
- At most 8 connections are open at once. When a 9th arrives the oldest is dropped, and
  a connection idle for 5 s is closed.

The UI is expected to poll: `/api/download` about once a second while a download runs,
`/api/games` every few seconds on the browse screen.

## `GET /api/status`

```json
{"name":"console-a","node":"860767e613fbb485","protocol":5,"share":"Hdd:\\Games",
 "games":3,"peers":1,"download":"idle","queued":0}
```

`games` is the number of games this console shares, `peers` the number of consoles
currently seen on the LAN, `download` the download state (below), `queued` how many
downloads wait their turn behind it.

## `GET /api/peers`

```json
{"peers":[{"name":"console-b","ip":"192.168.1.20","system":"xbox360","games":5,
           "seeder":true,"last_seen_ms":1200}]}
```

`system` is what it runs on, `"xbox360"`, `"xbox"` (the original) or `"pc"`, or `null` from a node that doesn't say.

## `GET /api/games`

Every game on this console, and every peer's that this console is offered (an original Xbox isn't offered Xbox 360
games: PROTOCOL.md), one row per id.

```json
{"games":[{"id":"0102...","title":"Some Game","size":7838695424,"title_id":"4D5307E6",
           "kind":"god","seeders":2,"local":false,"downloading":false}]}
```

- `title_id`: eight hex digits, or `null` when it isn't known.
- `kind`: `"god"`, `"arcade"` or `"xbox"` for a content package, `"xbe"` for an original Xbox game in a folder, `"folder"`
  for another folder game.
- `seeders`: how many other consoles offer it.
- `local`: this console already has it, so it cannot be downloaded again.
- `downloading`: it is the current download.

## `GET /api/local`

The games this console shares.

```json
{"games":[{"id":"0102...","title":"Some Game","size":7838695424,"files":42,
           "path":"Hdd:\\Games\\Some Game","boxed":false}]}
```

## `GET /api/download`

The current (or last) download.

```json
{"state":"downloading","id":"0102...","title":"Some Game","size":7838695424,
 "received":1048576000,"percent":13,"rate":11534336,"eta_s":589,
 "chunks_done":4000,"chunk_count":29902,"seeders":2,"path":null,"error":null}
```

| `state` | Meaning |
| --- | --- |
| `idle` | Nothing running. All other fields are null or 0. |
| `searching` | Waiting for a seeder to answer. |
| `downloading` | Receiving chunks. `rate` is bytes/s over the last second; `eta_s` is null when `rate` is 0. |
| `verifying` | All chunks received; checking the game id. |
| `done` | Verified and moved into the share; `path` is the folder. |
| `failed` | `error` says why. The partial folder is kept until cancel. |

`seeders` counts the consoles currently sending.

A download stopped by the node's end (Lumen ending for a game, or lgsd stopped) keeps its
partial folder and a note beside it, `.<id>.progress`, of the chunks that had come: started
again, it carries on from them, `received` and `chunks_done` counting them from the start.
Lumen starts again the downloads it had still to do; lgsd starts what `--request` asks for.

## `POST /api/download/start` — `id=<game id>`

Starts downloading a game into this console's share. Returns the download object
(`state` is `searching`) with status 200. While a download runs, the game is queued
behind it instead, returning where it is in the queue (1 is next):

```json
{"queued":1,"id":"0102...","title":"Some Game"}
```

Or:

| Status | `error` |
| --- | --- |
| 400 | id missing or not 32 lowercase hex characters |
| 404 | no console is sharing that game |
| 409 | that game is downloading already |
| 409 | that game is queued already |
| 409 | the queue is full (32 wait at most) |
| 409 | that game is already in the share |
| 409 | this console can't run that game |

Only one download runs at a time. A finished or failed download is replaced by the new
one. When one ends (done, failed or cancelled) the first waiting starts at the node's next
step, so a client polling `/api/download` can miss a `done` between two downloads; the
games list and `/api/local` show what came. A download no console has shared for 20 s goes
to the back of the queue when one waiting is shared.

## `POST /api/download/cancel`

Stops the current download and deletes its partial folder (only the files the manifest
names, then the empty directories) and its progress note. After `done`, it only clears the
status; the downloaded game stays. Always returns the download object, now `idle`; the
first waiting starts at the next step.

## `GET /api/queue`

The downloads waiting their turn, next first. `title` is null, and `size` 0, for a game no
console has been seen sharing since Lumen started (one carried on from an earlier run).

```json
{"queue":[{"id":"0102...","title":"Some Game","size":7838695424}]}
```

## `POST /api/queue/remove` — `id=<game id>`

Takes a waiting download out of the queue. Returns the queue, as `/api/queue` does, or 400
for a bad id and 404 when that game isn't queued.

## `POST /api/rescan`

Rescans the share folder, for games added or removed by hand, and returns the same
object as `/api/local`. Each game's id is recomputed, which reads up to 128 KiB per file.

## Examples

```bash
curl -s http://127.0.0.1:49702/api/games | jq .
curl -s -d id=0102030405060708090a0b0c0d0e0f10 http://127.0.0.1:49702/api/download/start
curl -s http://127.0.0.1:49702/api/download | jq '{state, percent, eta_s}'
curl -s -X POST http://127.0.0.1:49702/api/download/cancel
curl -s http://127.0.0.1:49702/api/queue | jq '.queue[].title'
```
