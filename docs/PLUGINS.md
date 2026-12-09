# Writing plugins

A plugin is a folder in `plugins\` beside `lumen.xex` with a `main.lua`. Lumen loads every plugin at start-up, in
name order, each in its own environment: globals a plugin sets stay its own, and it reads the shared ones (Lua's
libraries, `lumen`, `require`).

`PLUGIN.name` and `PLUGIN.dir` are the plugin's folder name and path.

Plugins run in Lumen's own thread, between frames. Nothing a plugin does may block for long: wait inside a task
(`lumen.spawn`) with `lumen.sleep`. A call into a plugin that runs for more than about 200 million Lua instructions
is stopped with an error, and the dashboard carries on. Errors in a plugin's code are logged with a traceback, shown as
a notification, and listed on the Plugins page; they never take the dashboard down.

## Lua

Lua 5.4.7 with its standard libraries, except `os.exit` and `os.execute`. `io` reaches every drive: `game:\`,
`hdd:\`, `usb0:\` to `usb2:\`, `dvd:\`. `require` finds modules in `lib\` beside `lumen.xex`, which has LuaSocket's and `json` (`require("json").decode(text)`:
JSON as Lua values, null as nil).

## The lumen table

| Call | What it does |
| --- | --- |
| `lumen.version`, `lumen.platform` | `"0.3.2"`; `"xbox360"` or `"host"` |
| `lumen.sep`, `lumen.base` | the path separator (`\` on the console); Lumen's folder |
| `lumen.join(a, b, ...)` | paths joined with `lumen.sep` |
| `lumen.log(...)` | a line in the log (`game:\lumen.log`), marked with the plugin's name |
| `lumen.notify(...)` | a notification on screen for 4 s |
| `lumen.now()` | milliseconds since a fixed point, for timing |
| `lumen.address()` | the console's IP address, or nil |
| `lumen.games()` | the library: `{ { name, kind, folder, dir, path, xex, title_id, version, disc, discs }, ... }`. `kind` is `"xex"` (a folder with a `default.xex`), `"god"`, `"arcade"` or `"xbox"` (an original Xbox game) for a package, or `"disc"` for the game in the disc drive, which comes and goes; `path` is the file `lumen.launch` takes, the `default.xex` or the package; `xex` is the same, for `"xex"` games only. `title_id` is eight hex digits, and it and the rest are missing when the file couldn't be read |
| `lumen.network()` | the games on the network that Game Share sees: `{ { name, kind, size, consoles, title_id, gone, here }, ... }`. `kind` is `"folder"`, `"god"`, `"arcade"` or `"xbox"`; `consoles` how many share it; `gone` true for a minute after its console stops sharing it; `here` when this console has it too. `title_id` is missing when it isn't known. Empty while Game Share is off |
| `lumen.rescan()` | scans the game folders again, as X on the games does, and returns how many games there are now |
| `lumen.gameshare()` | Game Share's node (docs/GAMESHARE.md): `{ running, state, name, folder, api }`, or nil and why when it's off. `api` is its control API's address (docs/gameshare/API.md); until `running`, `state` says what it's waiting for |
| `lumen.title(id)` | a title's name from Lumen's database, or nil; `id` is eight hex digits or a number |
| `lumen.set_title(id, name)` | names a title: stored in `lumen.db`, and the library renamed; true, or nil and why. A name a game's `.xex` or package gives never replaces it |
| `lumen.list(path)` | a folder: `{ { name, dir = true/false, size }, ... }`, or nil and why |
| `lumen.mkdir(path)` | makes a folder (its parent must be there); true when it's there, made or as it was, or nil and why |
| `lumen.launch(path)` | starts a `.xex` or a game's package, ending Lumen; returns nil and why if it can't. While the Guide is open it waits for it to close, as ending under it hangs the console |
| `lumen.setting(key)` | a setting's value as `lumen.ini` has it, `"yes"` for `online`, or nil for a key that isn't one. A plugin fetching from the internet by itself waits while `online` is `"no"` |
| `lumen.on(event, fn)` | `fn()` when it happens: `"library"`, the games scanned again; `"disc"`, what's in the disc drive changed; `"network"`, the games on the network changed |
| `lumen.disc()` | what's in the disc drive, or nil: `{ kind = "xbox360" \| "xbox" \| "other" \| "audio" }`; a game's `path` and `title_id`; a music CD's `disc_id` (MusicBrainz's), `toc` (as MusicBrainz's `toc` parameter takes it) and `tracks`, and its `album` and `artist` once they're known |
| `lumen.set_disc_info(disc_id, info)` | a music CD's details, `{ album, artist, year, release, tracks = { titles } }`: kept in `lumen.db` and shown at once, in the games, Music and Now Playing |
| `lumen.art_changed()` | covers may have changed (a plugin wrote some in `covers\`): the games look for them again |
| `lumen.menu(label, fn)` | adds an entry to Settings (Start on the games), above Lumen's own; `fn()` runs when it's chosen |

### HTTP and HTTPS

`lumen.http(url, options)`, inside a task, makes a request and waits for it, while the dashboard carries on. It returns
the response, or nil and why when none came (no connection, a refused certificate, a timeout). A response with any
status is a response: check `status`.

```lua
lumen.spawn(function()
	local response, err = lumen.http("https://example.com/data.json")
	if not response then
		return lumen.log("failed: " .. err)
	end
	lumen.log(response.status, response.headers["content-type"], #response.body)
end)
```

| Option | |
| --- | --- |
| `method` | `"GET"` (the default), `"POST"`, `"HEAD"`, `"PUT"`, ... |
| `body` | a string sent as the request's body |
| `headers` | `{ ["Name"] = "value", ... }` |
| `to` | a file to write the body to instead of returning it. It's written as `<to>.part` and renamed into place once all of it has come, and only for a 2xx status, so a failed download leaves what was there |
| `timeout_ms` | the whole request's limit, 30 s by default |
| `max_bytes` | the most of a body returned in memory, 16 MB by default; past it the request fails. Use `to` for more |
| `follow` | `false` to return a redirect rather than follow it (up to 10 are followed) |

The response: `status`, `body` (missing with `to`), `headers` (names in lower case) and `url` (after redirects).

- HTTP and HTTPS only; HTTPS is TLS 1.2. Certificates are checked against `cacert.pem` beside `lumen.xex`, Mozilla's
  roots, and against the console's clock, which has to be right: a wrong date fails every HTTPS request.
- At most 16 requests run at once, across all plugins. A request whose task ends or is cancelled is dropped.
- Requests, TLS handshakes included, run on a thread of Lumen's own, so none holds up a frame.

### Name lookups

`lumen.resolve(name, timeout_ms)`, inside a task, looks a name up through the console's DNS on a thread of its own,
and returns its IPv4 address as text, or nil and why. It gives up after `timeout_ms`, 10 s by default. Use it rather
than LuaSocket's lookups, which hold up the whole dashboard while they run, for up to 30 s on the console: look the
name up, then connect to the address.

```lua
local socket = require("socket")
lumen.spawn(function()
	local ip, err = lumen.resolve("example.com")
	if ip then
		local tcp = socket.tcp()
		tcp:settimeout(0)
		tcp:connect(ip, 80)
	end
end)
```

At most 4 lookups run at once, those given up on included.
- Requests send `User-Agent: Lumen/<version>`.

### Native plugins

C for what Lua can't do fast. A native plugin is a file beside `main.lua`: a shared library (`.so`) on a PC, and on
the console a system DLL (`.xex`, an xsdk plugin), which waits on an xsdk milestone (docs/xsdk-plugin-exports.md):
until then `lumen.native` says native plugins aren't on the console yet.

```lua
local fast = lumen.native("fast")   -- plugins\<name>\fast.xex on the console, fast.so on a PC
if fast then
	lumen.log(fast.name, fast.version, fast.add(2, 40))
end
```

`lumen.native(name)` loads the file (once: a second call gives the same plugin) and returns a table with the plugin's
`name`, `version` and its functions, or nil and why: not there, built for another version of the header, or its
`load` failed. A path with a separator is taken as it is. A function's error is a Lua error naming the plugin and the
function.

The C side is `include/lumen_native.h`; `tests/native/example.c` uses all of it. The plugin provides
`lumen_native_get`, returning its table (`LUMEN_NATIVE_VERSION`, its size, name, version, `load`, `unload`, functions);
each function is called with Lumen's host table, through which it reads its arguments (nil, booleans, 64-bit integers
and strings) and pushes its results.

- **No floating point:** xsdk plugins can't use it, so numbers are integers, and one with a fraction is `LUMEN_OTHER`.
- **No malloc of its own:** an xsdk plugin hasn't one, so the host lends Lumen's (`alloc`, `free`).
- **On Lumen's thread, outside the instruction budget:** a function that doesn't return holds the dashboard up.
- **Unloaded as Lumen ends,** each plugin's `unload` run first.

### Pages

`lumen.page{ title =, items =, empty =, on_back = }` opens a list on top of the current page and returns it.

- **items**: `{ label =, detail =, action = function(item, page) end }`. A plain string is a label with no action.
  `detail` shows on the right. A has no effect on items without an action.
- **empty**: the text shown when there are no items.
- **on_back**: `function(page)`, run on B. Return `true` to keep the page open; otherwise it closes.

| Method | |
| --- | --- |
| `page:set_items(items)` | replaces the items, keeping the selection where it can |
| `page:set_title(title)` | |
| `page:selected()` | the selected item and its index |
| `page:close()` | |
| `page:is_open()` | false once B or `close` has taken it off |

### Tasks

| Call | |
| --- | --- |
| `lumen.spawn(fn, ...)` | runs `fn(...)` as a task, a coroutine the dashboard resumes between frames; returns the task |
| `lumen.sleep(ms)` | inside a task, waits `ms` milliseconds; `lumen.sleep(0)` waits for the next frame |
| `lumen.every(ms, fn)`, `lumen.after(ms, fn)` | `fn()` every `ms`, or once after `ms`; return a task |
| `lumen.wait_socket(sock, writing, timeout_ms)` | inside a task, waits until a LuaSocket socket can be read (or written); true when ready |
| `task:cancel()`, `task:running()` | |

A task waiting on the network looks like this:

```lua
local socket = require("socket")
lumen.spawn(function()
	local udp = socket.udp()
	udp:setsockname("*", 49800)
	udp:settimeout(0)
	while true do
		local data, ip, port = udp:receivefrom()
		if data then
			lumen.log("from " .. ip .. ": " .. data)
		else
			lumen.sleep(50)
		end
	end
end)
```

## Sockets

`require("socket")` is [LuaSocket 3.1](https://lunarmodules.github.io/luasocket/): TCP, UDP, `socket.select`, DNS,
and the Lua modules (`socket.http`, `socket.url`, `ltn12`, `mime`). On the console:

- **IPv4 only.** `socket.tcp6()` and `socket.udp6()` fail when used.
- **Use `settimeout(0)` and wait in a task.** A blocking call stops the whole dashboard until it returns.
  `socket.http.request` blocks; use `lumen.http` instead.
- **Names block.** `socket.dns.toip`, and `connect`, `bind` or `sendto` given a name rather than an address, look it up
  there and then, holding up the dashboard. Look names up with `lumen.resolve` first.
- **No reverse DNS.** `socket.dns.tohostname` gives back the address.
- **No HTTPS** in LuaSocket: `lumen.http` has it.

## Bundled plugins

- **cdinfo**: a music CD's album, artist, year and track titles from MusicBrainz, by its disc ID, as it goes in, and
  its cover from the Cover Art Archive (docs/MUSIC.md, "Names and covers"), unless `online` is `no`.
- **covers**: a cover for each game without one, and a name for each title nothing else names (retail games, whose
  `.xex` is encrypted), through `lumen.http`, from the archive.org copy of XboxUnity's covers (docs/UI.md, "Covers"):
  by itself a few seconds after start, after a scan and as a disc goes in, unless `online` is `no`; "Fetch covers" in
  Settings runs it on a page that shows each title.
- **gameshare**: Game Share's UI, "Game Share" in Settings (docs/GAMESHARE.md): the games other consoles on the LAN
  share, downloading one (from every console that has it at once) with its progress, the consoles found, and this
  console's shared games. Lumen's node does the work; the plugin drives its control API at `lumen.gameshare().api`.
  A finished download scans the games again (`lumen.rescan`).
- **hello**: the API in one page: a ticking clock, a notification, a counting task.
- **netcheck**: tests LuaSocket and `lumen.http` on the console when "Network check" in Settings is opened (not at
  start-up, as its checks block for a few seconds), showing and logging `PASS`/`FAIL` for each step: UDP broadcast,
  TCP over loopback and over the LAN address, DNS, and HTTPS (a good certificate, and an expired one refused).

## Trying a plugin on a PC

`lumen_host` runs the same core and plugins on a PC, with a script of button presses and a text picture of the screen:

```bash
cd build/host/dist/Lumen
../../lumen_host --base . screen down a screen wait:1500 screen b screen
```

Steps: `up down left right a b x y lb rb start back`, `wait:<ms>` (simulated time), `screen` (the top page as text),
and `shot:<file.png>` (the screen as it would look). `lumen_sdl` runs it in a window instead (docs/BUILDING.md).
