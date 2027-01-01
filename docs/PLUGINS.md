# Plugins

Lumen's plugins are Lua scripts that add to the dashboard: pages of their own in the Menu, work in the background, the
internet, the LAN, the games library and the disc drive. The bundled ones are plugins too: covers and names for your
games, music CD lookups, Game Share's pages and a network checker are all written against the same API as yours.

This page has everything you need to write one:

1. [What a plugin can do](#what-a-plugin-can-do), for ideas.
2. [Your first plugin](#your-first-plugin), in five minutes.
3. [Building a real one](#building-a-real-one): a walkthrough, step by step, of a plugin that picks a game for you.
4. [How plugins run](#how-plugins-run): the few rules that matter.
5. [Working on a plugin](#working-on-a-plugin): trying it on a PC, sending it to the console, reloading it in seconds.
6. [The API](#the-api), every call.

[PLUGIN_COOKBOOK.md](PLUGIN_COOKBOOK.md) has recipes to copy: fetching JSON, downloading with progress, settings for
your plugin, reacting to discs, talking to a PC, and more.

## What a plugin can do

A plugin can:

- **Add pages.** An entry in the Menu that opens a list of your own, whose items do things when chosen, updating
  while it's open, with a picture beside it; and ask for text with the on-screen keyboard.
- **Act on a game.** Items on a game's page, which Y on a game opens: look it up, show its size, back up its saves.
- **Have settings.** List them, and Lumen makes their page and keeps their values.
- **Run in the background.** Tasks that wait, poll and loop without holding up the dashboard; timers that fire every
  so often.
- **Reach the internet.** HTTP and HTTPS, with certificates checked, downloads straight to a file, all off the
  dashboard's thread. DNS lookups that don't block.
- **Talk on the LAN.** TCP and UDP through LuaSocket, broadcasts included.
- **Know your games.** The library, each game's name, kind, title ID and path; start one; rename a title; scan again;
  write covers that show at once.
- **Follow what happens.** Hear when the library changes, a disc goes in, or the games on the network change.
- **Read the disc drive.** What's in it, and for a music CD its disc ID and table of contents, to look it up.
- **Remember things.** Values that last across starts, kept in Lumen's database for you.
- **Read and write files** on every drive, and make folders.
- **Go native** when Lua is too slow: C functions in a shared library beside `main.lua` (on a PC for now).

Some ideas, from small to ambitious:

- A **random game picker** (the walkthrough below builds it).
- **Recently played**, or play time per game, kept with `lumen.store` and shown on a page.
- **News and updates**: a feed from a site you like, read over HTTPS.
- **Achievements or game info** from an online database, by title ID.
- **Wake on LAN** for your PC or NAS, a UDP broadcast away.
- **A remote control**: a small HTTP server in a task, so a phone on the LAN can browse or start games.
- **Server status** for your game servers, a TCP connect every minute, a notification when one goes down.
- **Backups**: copy saves or `lumen.ini` to a USB drive on a schedule.
- **A clock or weather page** for when the console sits idle.
- **Your own Game Share UI**, or a different take on covers, as the bundled plugins are only plugins.

## Your first plugin

A plugin is a folder in `plugins\` beside `lumen.xex` with a `main.lua` in it. Make
`plugins\hello_world\main.lua`:

```lua
lumen.about({ description = "My first plugin", version = "1.0", author = "You" })

lumen.menu("Hello, world", function()
	lumen.page({
		title = "Hello, world",
		items = {
			{ label = "Say hello", action = function() lumen.notify("Hello!") end },
			{ label = "Games", detail = #lumen.games() .. " in the library" },
			{ label = "Lumen", detail = lumen.version .. " on " .. lumen.platform },
		},
	})
end)
```

Start Lumen, press Start for the Menu, and choose Plugins: "Hello, world" is at the top. A on it opens your page; A on
"Say hello" shows a notification in the corner. Manage plugins, on the same page, lists it, with what `lumen.about`
says of it.

That's the whole shape of a plugin: code that runs once at start-up and registers what it does (a menu entry here),
and functions Lumen calls later (when the entry or an item is chosen).

## Building a real one

This builds a plugin that picks a game for you to play, one step at a time. The finished plugin is
[examples/plugins/random_game/main.lua](../examples/plugins/random_game/main.lua); copy that folder into `plugins\` to
try it, or follow along from an empty `main.lua`.

### 1. A menu entry and a page

Every plugin with a page starts the same way: an entry in the Menu, and a function that opens the page.

```lua
lumen.about({ description = "Picks a game for you to play", version = "1.0" })

local function open()
	lumen.page({ title = "Random game", items = { "Nothing yet" } })
end

lumen.menu("Random game", open)
```

An item that's only a string is a line of text that A does nothing on.

### 2. The library

`lumen.games()` gives the library as a list of tables, one a game, each with its `name`, `kind`, `path` and more.
The disc in the drive is in it too, with `kind` `"disc"`; a random pick shouldn't land on it, as it may be gone by
the time you choose it.

```lua
local function candidates()
	local games = {}
	for _, game in ipairs(lumen.games()) do
		if game.kind ~= "disc" then
			games[#games + 1] = game
		end
	end
	return games
end

local function pick()
	local games = candidates()
	if #games == 0 then
		return nil
	end
	return games[math.random(#games)]
end
```

### 3. Items that do things

An item with an `action` runs it on A, given the item and the page. `page:set_items` changes what the page shows,
keeping the selection where it can, so "Pick another" can pick again in place.

```lua
local function open()
	local page
	local game = pick()

	local function items()
		local list = {}
		if game then
			list[#list + 1] = { label = game.name, detail = game.title_id and ("Title " .. game.title_id) or "" }
			list[#list + 1] = {
				label = "Start it",
				action = function()
					local ok, err = lumen.launch(game.path)
					if not ok and err then
						lumen.notify("Can't start " .. game.name .. ": " .. err)
					end
				end,
			}
		end
		list[#list + 1] = {
			label = "Pick another",
			action = function()
				game = pick()
				page:set_items(items())
			end,
		}
		return list
	end

	page = lumen.page({ title = "Random game", items = items(), empty = "No games to pick from." })
end
```

`lumen.launch` ends Lumen and starts the game, so it only comes back when it couldn't, with why.

### 4. Remembering things

`lumen.store` keeps values for your plugin in Lumen's database, so they're still there after Lumen starts again:
strings, numbers, booleans, and tables of them. Here it keeps the last five picks, so the next pick avoids them:

```lua
local REMEMBERED = 5

local function pick()
	local games = candidates()
	if #games == 0 then
		return nil
	end
	local recent = lumen.store.get("recent", {})   -- {} the first time, when nothing's saved
	local fresh = {}
	for _, game in ipairs(games) do
		local seen = false
		for _, path in ipairs(recent) do
			seen = seen or path == game.path
		end
		if not seen then
			fresh[#fresh + 1] = game
		end
	end
	local pool = #fresh > 0 and fresh or games
	local game = pool[math.random(#pool)]
	table.insert(recent, 1, game.path)
	recent[REMEMBERED + 1] = nil
	lumen.store.set("recent", recent)
	return game
end
```

Each `set` writes to the disk, so save when something changes, not every frame.

### 5. A setting of its own

The finished plugin adds a "Kind" item: A on it goes through Any kind, Games on Demand, Arcade, Original Xbox and
Folder games, the pick limited to that kind, and the choice saved with `lumen.store` so it lasts: an item whose detail
shows the value and whose action moves it on and saves it, right on the plugin's page. For settings kept apart, on a
page of their own, `lumen.settings` lists them and Lumen makes the page ([Settings](#settings)). The finished plugin
also offers "Pick another like this" on every game's page, with `lumen.game_action` ([Actions on a game](#actions-on-a-game)).

### 6. Trying it

Send it to the console and reload it, without restarting Lumen ([Working on a plugin](#working-on-a-plugin)):

```bash
python3 tools/deploy.py <console address> --token <dev.txt's token> --plugin examples/plugins/random_game
```

## How plugins run

**Loading.** Lumen loads every plugin at start-up, in folder-name order, running each `main.lua` once. A plugin
registers what it does then (menu entries, event handlers, timers) and returns; Lumen calls into it afterwards.

**Its own globals.** Each plugin runs in an environment of its own: globals it sets stay its own, and it reads the
shared ones (Lua's libraries, `lumen`, `require`). `PLUGIN.name` and `PLUGIN.dir` are its folder's name and path.

**One thread, between frames.** Plugins run on Lumen's own thread, between frames, so nothing a plugin does may take
long: the screen waits for it. Anything that waits (for time, the network, a file to download) goes in a task
(`lumen.spawn`), which waits with `lumen.sleep`, `lumen.http`, `lumen.resolve` or `lumen.wait_socket`, the dashboard
carrying on meanwhile.

```lua
-- Wrong: holds the whole dashboard up for five seconds.
local start = lumen.now()
while lumen.now() - start < 5000 do end

-- Right: waits in a task.
lumen.spawn(function()
	lumen.sleep(5000)
	lumen.notify("Five seconds later")
end)
```

**A budget.** A call into the plugins that runs past about 200 million Lua instructions (a few seconds) is stopped
with an error, so a loop that never ends can't hang the dashboard. The count starts again each time Lumen calls in:
loading a plugin, an item chosen, an event, and each frame's tasks, which share one count between them. A task that
does a little each time it wakes never comes near it.

**Errors don't take Lumen down.** An error in a plugin's code is logged with a traceback, shown as a notification,
and listed on Menu > Plugins > Manage plugins, where A on the plugin shows it. The plugin's other callbacks carry on.

**What it leaves.** Plugins' pages close and their tasks stop when the plugins are reloaded or Lumen ends. Starting
a game ends Lumen, plugins and all; nothing of a plugin runs while a game plays.

## Working on a plugin

**On a PC.** `lumen_host` and `lumen_sdl` run the same core and plugins on a PC (docs/BUILDING.md has how to build
them). `lumen_sdl` is a window you drive with the keyboard or a gamepad. `lumen_host` takes a script of button presses
and prints the screen as text, which is quick for trying a change:

```bash
cd build/host/dist/Lumen
mkdir -p plugins/my_plugin && cp ~/my_plugin/main.lua plugins/my_plugin/
../../lumen_host --base . start screen a wait:1500 screen b screen
```

Steps are `up down left right a b x y lb rb start back`, `wait:<ms>` (time passing, simulated), `real:<ms>` (time
passing by the clock, for the network), `until:<text>` and `until-not:<text>` (by the clock until the screen has that
text, or no longer has it, up to 30 s: what the tests wait with for the network), `screen` (the top page as text, with notifications), and `shot:<file.png>`
(the screen as it would look). Its log, with your plugin's `lumen.log` lines, goes to the terminal. `--lua "<code>"`
runs a line of Lua first, for poking at the API:

```bash
../../lumen_host --base . --lua 'for _, g in ipairs(lumen.games()) do print(g.name, g.kind) end'
```

**On the console, without restarting.** With `dev.txt` beside `lumen.xex` (docs/CONSOLE.md, "Working over the
network"), `tools/deploy.py` sends a plugin's folder and has Lumen load its plugins afresh, in a second or two:

```bash
python3 tools/deploy.py 192.168.1.20 --token sesame42 --plugin ~/my_plugin
```

The folder goes in as `plugins\<its name>`. Menu > Plugins > Manage plugins > Reload plugins does the same from the controller,
for a plugin copied over by hand. With `net_log.txt` set up as well, your plugin's log lines come to the PC as they're
written.

**When something's wrong:**

- **Menu > Plugins > Manage plugins** says whether each plugin loaded, and A on one shows its error.
- **The log** (`lumen.log` beside `lumen.xex`, or the PC's terminal) has every `lumen.log` line, marked with the
  plugin's name, and each error with its traceback.
- **A page that doesn't change**: call `page:set_items` after changing what the items are made from.
- **The screen freezes for a moment**: something waits outside a task. Move it into `lumen.spawn`.
- **HTTPS fails everywhere on the console**: its clock is wrong, and certificates are checked against it.

## The API

Everything is in the `lumen` table, plus the libraries in `lib\` (`require("json")`, `require("format")`, LuaSocket).

### Lua itself

Lua 5.4.7 with its standard libraries, except `os.exit` and `os.execute`. `io` reaches every drive: `game:\` (Lumen's
folder), `hdd:\`, `usb0:\` to `usb2:\`, `dvd:\`. `require` finds modules in `lib\` beside `lumen.xex`.

### About the plugin

| Call | |
| --- | --- |
| `PLUGIN.name`, `PLUGIN.dir` | the plugin's folder name and path |
| `lumen.about{ description, version, author }` | what Manage plugins says of it: its version beside its name, and on its own page the description and author. Each is optional |
| `lumen.version`, `lumen.platform` | `"0.5.5"`; `"xbox360"`, `"xbox"` (the original Xbox) or `"host"` |
| `lumen.base`, `lumen.sep` | Lumen's folder; the path separator (`\` on the console) |
| `lumen.join(a, b, ...)` | paths joined with `lumen.sep` |

### Saying things

| Call | |
| --- | --- |
| `lumen.log(...)` | a line in the log, marked with the plugin's name; values are joined with spaces |
| `lumen.notify(...)` | a notification in the corner for 4 s |

### Pages

`lumen.page{ title =, items =, empty =, image =, on_back = }` opens a list on top of the current page and returns it.

- **items**: a list. Each is a table, `{ label =, detail =, image =, action = function(item, page) end }`, or a string,
  which is a label with no action. `detail` shows on the right. A does nothing on an item without an action.
- **image**: a picture shown beside the list (PNG, JPEG, TGA or BMP), up to 400 by 400 and never made bigger: an
  item's while it's selected, else the page's. A path in the plugin's folder unless it says otherwise
  (`covers\<title ID>.jpg` under `lumen.base`, a file you downloaded). Each is made smaller once, on a thread of its
  own, and kept in `cache\pictures\`, so even a large one doesn't hold up the page; it shows a moment after it's
  first chosen.
- **empty**: the text shown when there are no items.
- **on_back**: `function(page)`, run on B. Return `true` to keep the page open; otherwise it closes.

| Method | |
| --- | --- |
| `page:set_items(items)` | replaces the items, keeping the selection where it can |
| `page:set_empty(text)` | changes the text shown when there are no items |
| `page:set_title(title)` | |
| `page:set_image(path)` | the page's picture, shown when the selected item has none; nil for none |
| `page:selected()` | the selected item and its index |
| `page:close()` | |
| `page:is_open()` | false once B or `close` has taken it off |

### Asking for text

| Call | |
| --- | --- |
| `lumen.ask(title, initial, max_bytes)` | inside a task, asks the player for a line of text, the on-screen keyboard on the console over everything with `title` above it and `initial` typed already, up to `max_bytes` (256 by default); returns the text, or nil when it's cancelled. One question at a time, across all plugins: a second gets nil and why |

```lua
lumen.spawn(function()
	local name = lumen.ask("What should I call you?", lumen.store.get("name", ""))
	if name then
		lumen.store.set("name", name)
		lumen.notify("Hello, " .. name)
	end
end)
```

### Dialogs

A dialog is a box over the page: a title, words, perhaps a picture and a progress bar, and one to four buttons. While
it's open the controller is its own: left and right choose a button, A presses it, B closes it with no answer. Words that don't
fit on the screen scroll with up and down, the title and the buttons staying where they are.

| Call | |
| --- | --- |
| `lumen.dialog{ title =, text =, image =, progress =, status =, buttons =, selected = }` | inside a task, opens one and returns it, or nil and why when one is open already (there's one at a time, across all plugins). All are optional: `text` may have several lines; `image` is a file, in the plugin's folder unless the path says otherwise; `progress` is the bar, 0 to 1, with `status` under it; `buttons` are the labels, `{ "OK" }` by default; `selected` is the button chosen at first, 1 by default, so put the safe one there |
| `dialog:wait()` | waits until it's closed; returns the button's place and label, or nil for B |
| `dialog:update{ ... }` | changes what's given, as `lumen.dialog` takes it; `image = false` and `progress = false` take those away |
| `dialog:is_open()`, `dialog:answer()` | whether it's still open, and the answer so far, for a task that's busy meanwhile |
| `dialog:close()` | closes it without an answer |

docs/HIG.md says how to word a dialog, and the order of its buttons.

It goes by itself when the task that opened it ends, so a plugin that fails doesn't leave the player stuck behind it.

```lua
lumen.spawn(function()
	local dialog = lumen.dialog({ title = "Delete the list?", text = "It can't be brought back.", buttons = { "Cancel", "Delete" } })
	if dialog and dialog:wait() == 2 then
		lumen.store.remove("list")
	end
end)
```

### The menu

| Call | |
| --- | --- |
| `lumen.menu(label, fn, { area = })` | adds an entry to the Menu (Start on the games); `fn()` runs when it's chosen. It goes on the Plugins page unless `area` says another of the Menu's: `"games"` (Menu > Games, as the covers plugin's Fetch covers), `"music"` (the Music page, before Music folders), `"gameshare"` (Menu > Game Share, while Game Share is on, as the gameshare plugin's pages) or `"system"` (Menu > System, as netcheck's Network check) |

### Actions on a game

Y on a game opens its page: Start, Favorite, Open its folder, then what plugins offer for it, then what it is.

| Call | |
| --- | --- |
| `lumen.game_action(label, fn, when)` | adds an item to games' pages; `fn(game)` runs when it's chosen, `game` as `lumen.games()` gives them. `when(game)`, when given, says whether a game has it: true, or the text to show beside it; false or nil leaves it off |

```lua
lumen.game_action("Search online", function(game)
	lumen.notify("Looking up " .. game.name)
end, function(game)
	return game.title_id ~= nil
end)
```

### Settings

`lumen.settings(list, on_change)` lists what the player can choose; Lumen makes their page, on the plugin's page in
Menu > Plugins > Manage plugins, and keeps each with `lumen.store` under its key. It returns a table to read them from:
`settings.<key>` is the value now (its default until one's chosen), and `settings.<key> = value` sets it.

Each setting is `{ key =, label =, ... }` and one of:

- **a choice**: `choices = { ... }`, A going through them in turn; `default` is the first unless given.
- **a switch**: `default = true` or `false`, shown as On or Off.
- **text**: `default = "..."` (or none), asked for with the keyboard, up to `max` bytes (256).

`on_change(key, value)`, when given, runs after one is changed on the page.

| Call | |
| --- | --- |
| `lumen.settings(list, on_change)` | as above; once per plugin, a second call replacing the first |
| `lumen.open_settings()` | opens the plugin's settings page, as from your own page or menu entry |

```lua
local settings = lumen.settings({
	{ key = "units", label = "Units", choices = { "Celsius", "Fahrenheit" } },
	{ key = "city", label = "City", default = "London", max = 40 },
	{ key = "on_start", label = "Show at start", default = false },
})
lumen.log("weather for " .. settings.city .. " in " .. settings.units)
```

### Tasks and timers

| Call | |
| --- | --- |
| `lumen.spawn(fn, ...)` | runs `fn(...)` as a task, a coroutine the dashboard resumes between frames; returns the task |
| `lumen.sleep(ms)` | inside a task, waits `ms` milliseconds; `lumen.sleep(0)` waits for the next frame |
| `lumen.every(ms, fn)`, `lumen.after(ms, fn)` | `fn()` every `ms`, or once after `ms`; each returns its task |
| `lumen.wait_socket(sock, writing, timeout_ms)` | inside a task, waits until a LuaSocket socket can be read (or written); true when ready, false at the timeout |
| `task:cancel()`, `task:running()` | stops a task; whether it's still going |
| `lumen.now()` | milliseconds since a fixed point, for timing |

### Events

| Call | |
| --- | --- |
| `lumen.on(event, fn)` | `fn()` when it happens: `"library"`, the games scanned again; `"disc"`, what's in the disc drive changed; `"network"`, the games on the network changed; `"clock"`, a plugin set the console's clock |

### Saved values

Each plugin's own, kept in `lumen.db` as JSON, lasting across starts. A plugin can't see another's.

| Call | |
| --- | --- |
| `lumen.store.get(key, default)` | the value saved under `key`, or `default` (nil if not given) when there's none |
| `lumen.store.set(key, value)` | saves a string, number, boolean, or a table of them; nil removes it. True, or nil and why (a function, say) |
| `lumen.store.remove(key)` | |
| `lumen.store.keys()` | the plugin's keys, sorted |

Each `set` waits for the disk: save when something changes, not every frame.

### Games

| Call | |
| --- | --- |
| `lumen.games()` | the library: `{ { name, kind, folder, dir, path, xex, title_id, version, disc, discs, favorite }, ... }`. `kind` is `"xex"` (a folder with a `default.xex`), `"xbe"` (an original Xbox game, a folder with a `default.xbe`), `"god"`, `"arcade"` or `"xbox"` (an original Xbox game) for a package, or `"disc"` for the game in the disc drive, which comes and goes; `path` is the file `lumen.launch` takes, the `default.xex`, the `default.xbe` or the package; `xex` is the same, for `"xex"` games only. `title_id` is eight hex digits, and it and the rest are missing when the file couldn't be read |
| `lumen.exif(path)` | a JPEG's EXIF: `{ orientation, taken, make, model, width, height }`, `orientation` 1 to 8 as EXIF has it, `taken` as `"2026-12-10 21:35:07"`, each there when the file says it; nil when it has none |
| `lumen.tags(path)` | a music file's tags (MP3's ID3, FLAC's and Ogg's Vorbis comments): `{ title, artist, album, album_artist, track, disc, picture }`, each there when the file says it, `picture` true when it holds one; nil when it has none |
| `lumen.launch(path)` | starts a `.xex` or a game's package, ending Lumen; returns nil and why if it can't. While the Guide is open it waits for it to close, as ending under it hangs the console |
| `lumen.rescan()` | scans the game folders again, as X on the games does, and returns how many games there are now |
| `lumen.title(id)` | a title's name from Lumen's database, or nil; `id` is eight hex digits or a number |
| `lumen.set_title(id, name)` | names a title: stored in `lumen.db`, and the library renamed; true, or nil and why. A name a game's `.xex` or package gives never replaces it |
| `lumen.art_changed()` | covers may have changed (a plugin wrote some in `covers\`, as `<title ID>.jpg` or `.png`): the games look for them again |

### The disc drive and music CDs

| Call | |
| --- | --- |
| `lumen.disc()` | what's in the disc drive, or nil: `{ kind = "xbox360" \| "xbox" \| "other" \| "audio" }`; a game's `path` and `title_id`; a music CD's `disc_id` (MusicBrainz's), `toc` (as MusicBrainz's `toc` parameter takes it) and `tracks`, and its `album` and `artist` once they're known |
| `lumen.set_disc_info(disc_id, info)` | a music CD's details, `{ album, artist, year, release, tracks = { titles } }`: kept in `lumen.db` and shown at once, in the games, Music and Now Playing |

### Game Share

| Call | |
| --- | --- |
| `lumen.gameshare()` | Game Share's node (docs/GAMESHARE.md): `{ running, state, name, folder, api }`, or nil and why when it's off. `api` is its control API's address (docs/gameshare/API.md); until `running`, `state` says what it's waiting for |
| `lumen.network()` | the games on the network that Game Share sees: `{ { name, kind, size, consoles, title_id, gone, here }, ... }`. only those this console can start. `kind` is `"folder"`, `"xbe"` (an original Xbox game in a folder), `"god"`, `"arcade"` or `"xbox"`; `consoles` how many share it; `gone` true for a minute after its console stops sharing it; `here` when this console has it too. `title_id` is missing when it isn't known. Empty while Game Share is off |

### Files and settings

| Call | |
| --- | --- |
| `lumen.list(path)` | a folder: `{ { name, dir = true/false, size }, ... }`, or nil and why |
| `lumen.mkdir(path)` | makes a folder (its parent must be there); true when it's there, made or as it was, or nil and why |
| `lumen.setting(key)` | a setting's value as `lumen.ini` has it (`"yes"` for `online`), or nil for a key that isn't one. A plugin fetching from the internet by itself waits while `online` is `"no"` |
| `lumen.address()` | the console's IP address, or nil |

### The console

What the console's kernel says and does. A PC has none of it to set: there, what changes something returns nil and why.

| Call | |
| --- | --- |
| `lumen.clock()` | the time and zone: `{ time, offset, can_set, can_set_zone, zone }`. `time` is in seconds since 1970, UTC, with a fraction; `offset` the minutes east of UTC now, summer time included, so `time + offset * 60` is local time; `can_set` whether `lumen.set_time` works here, `can_set_zone` whether `lumen.set_time_zone` does; `zone` as `lumen.set_time_zone` takes it |
| `lumen.set_time(seconds)` | sets the console's clock, in seconds since 1970, UTC; true, or nil and why. Plugins hear the event `"clock"` |
| `lumen.set_time_zone(zone)` | sets the console's time zone; true, or nil and why |
| `lumen.console()` | `{ kernel, memory_free, memory_total, temperatures, language, region, tray }`: memory in bytes; `temperatures` in degrees Celsius, `{ cpu, gpu, memory, board }`; `language` as `"en"`; `region`, its games', `"America"`, `"Japan"` or `"Europe"`; `tray`, the disc drive's, `"open"`, `"empty"`, `"disc"` or `"moving"`. Each is there when this console says it |
| `lumen.set_tray(state)` | opens or closes the disc tray: `"open"` or `"closed"`; true, or nil and why |
| `lumen.power(action)` | `"off"` turns the console off, `"restart"` starts it again, `"dashboard"` ends Lumen as Menu > Exit does; nil and why when it can't (an FTP copy is running, say) |

| | Original Xbox | Xbox 360 |
| --- | --- | --- |
| `lumen.clock` | yes | yes |
| `lumen.set_time` | yes | yes |
| `lumen.set_time_zone` | yes | not yet |
| `lumen.console` | all but `gpu` and `memory` temperatures | `kernel`, memory and `language` |
| `lumen.set_tray`, `lumen.power` `"off"` and `"restart"` | yes | not yet |

A zone is what the consoles store: winter's offset, and a rule for summer time, from which they work out the days.

```lua
lumen.set_time_zone({
	offset = -480, name = "PST",                      -- minutes east of UTC in winter; 1 to 4 characters
	summer_name = "PDT", summer_shift = 60,           -- what summer time adds, 60 unless said
	summer_starts = { 3, 2, 0, 2 },                   -- { month, week, day, hour }: March's 2nd Sunday at 2:00
	summer_ends = { 11, 1, 0, 2 },                    -- week 5 is the last, day 0 Sunday, the hour local time
	summer_on = true,                                 -- false keeps the rule but not summer time
})
```

A zone without summer time has only `offset` and `name`. The zone lasts: it's written to the console's settings (its
EEPROM, on the original Xbox), which other dashboards and games read too, and which wear a little with each write. Set
it when the player chooses one, not at each start. Only the clock's own settings can be written; the console's serial
number, keys and regions are out of plugins' reach.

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
- Requests send `User-Agent: Lumen/<version>`.

To follow a download, give `progress` in `options`: a function called each frame with the bytes so far and all of them (0
while the server hasn't said); returning false stops the request, which then gives nil and `"cancelled"`. A download to a
file (`to`) also ends when nothing comes for 30 s, so its `timeout_ms` can be long.

### Checking and unpacking downloads

Each works inside a task, on a thread of its own, so the dashboard doesn't wait. `progress`, where taken, is called each
frame with the bytes done and all of them; returning false stops it.

| Call | |
| --- | --- |
| `lumen.sha256(path, progress)` | a file's SHA-256 as 64 hex digits, or nil and why |
| `lumen.verify(data, signature, key)` | true when `signature` (DER, ECDSA over SHA-256, as `openssl dgst -sha256 -sign` writes) is `data`'s under `key`, a public key in PEM; else nil and why |
| `lumen.unzip(zip, folder, files, progress)` | unpacks `files`, a list of `{ path =, size =, sha256 = }`, from a zip or a 7z into `folder`, and nothing else in it. Every file must have its size and SHA-256 before any is put in place, so a bad or stopped one leaves what was there as it was. Paths use `/`, stay in the folder, and have names of up to 37 characters, as a FATX disk needs; a file called something else in it has that name in `from`. A 7z's files are packed in blocks, each unpacked in memory, so one with a block over 200 MB is refused, as are ones with a password or packed with PPMd, BZip2 or Deflate. True, or nil and why |

```lua
local dialog = lumen.dialog({ title = "Downloading", progress = 0, buttons = { "Cancel" } })
local got, err = lumen.http(url, { to = path, timeout_ms = 3600000, progress = function(done, all)
	dialog:update({ progress = done / math.max(all, 1) })
	return dialog:is_open()
end })
```

### Name lookups

`lumen.resolve(name, timeout_ms)`, inside a task, looks a name up through the console's DNS on a thread of its own,
and returns its IPv4 address as text, or nil and why. It gives up after `timeout_ms`, 10 s by default. Use it rather
than LuaSocket's lookups, which hold up the whole dashboard while they run, for up to 30 s on the console: look the
name up, then connect to the address. At most 4 lookups run at once, those given up on included.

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

### Sockets

`require("socket")` is [LuaSocket 3.1](https://lunarmodules.github.io/luasocket/): TCP, UDP, `socket.select`, DNS,
and the Lua modules (`socket.http`, `socket.url`, `ltn12`, `mime`). On the console:

- **IPv4 only.** `socket.tcp6()` and `socket.udp6()` fail when used.
- **Use `settimeout(0)` and wait in a task** (`lumen.wait_socket`, or `lumen.sleep` between tries). A blocking call
  stops the whole dashboard until it returns. `socket.http.request` blocks; use `lumen.http` instead.
- **Names block.** `socket.dns.toip`, and `connect`, `bind` or `sendto` given a name rather than an address, look it up
  there and then, holding up the dashboard. Look names up with `lumen.resolve` first.
- **No reverse DNS.** `socket.dns.tohostname` gives back the address.
- **No HTTPS** in LuaSocket: `lumen.http` has it.
- **Loopback:** the Xbox 360 can't bind 127.0.0.1 or its own address; listen on every address (`"*"`) instead.
- **On the original Xbox**, IPv6 and multicast (`setoption("ip-add-membership")`) fail, as there; reverse DNS gives back the address.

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

### Libraries in lib\

| Module | |
| --- | --- |
| `json` | `json.decode(text)`: JSON as Lua values, objects as tables, arrays as sequences, null as nil; nil and why for text that isn't JSON. `json.encode(value)`: a value as JSON text, a table with keys 1 to n an array and any other an object, its keys sorted; nil and why for what JSON can't hold |
| `format` | text for numbers as Lumen's pages show them: `format.size(bytes)` ("3.1 MB"), `format.duration(seconds)` ("2m 5s", "--" for nil), `format.count(n, word, plural)` ("1 game", "3 games") |
| `socket`, `socket.http`, `socket.url`, `ltn12`, `mime` | LuaSocket (above) |

A plugin can bring modules of its own: `require` looks in `lib\` only, so put them there, or load them from the
plugin's folder with `dofile(lumen.join(PLUGIN.dir, "util.lua"))`.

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

## The bundled plugins

Each is a working example of part of the API, worth reading when writing something similar:

| Plugin | What it does | Read it for |
| --- | --- | --- |
| **netcheck** | Menu > System > Network check: tests sockets, DNS and HTTPS on the console, `PASS`/`FAIL` for each | sockets in tasks, `lumen.wait_socket`, a page filling in as work goes on |
| **clock** | Menu > System > Clock: the console's time from an NTP server, at start or when asked, or typed; its time zone from a list | `lumen.set_time`, `lumen.set_time_zone`, UDP with `lumen.wait_socket`, a page kept up to date, `lumen.settings` |
| **covers** | a cover for each game without one, and a name for each title nothing else names, from the archive.org copy of XboxUnity's covers, then a cover pack on GitHub (docs/UI.md, "Covers"); "Fetch covers" in Menu > Games shows each title as it goes | `lumen.http` downloads with `to`, `lumen.set_title`, `lumen.art_changed`, events, the `online` setting |
| **homebrew** | Menu > Games > Get homebrew: finds, installs, updates, starts and removes Xbox 360 homebrew from Lumen's own list and xenosworks' signed catalogue (docs/HOMEBREW.md) | `lumen.dialog` for questions and progress, `lumen.http` with `progress`, `lumen.verify`, `lumen.sha256`, `lumen.unzip` |
| **cdinfo** | a music CD's album, artist, year and track titles from MusicBrainz as it goes in, and its cover from the Cover Art Archive (docs/MUSIC.md) | `lumen.disc`, `lumen.set_disc_info`, JSON APIs |
| **gameshare** | Game Share's pages (docs/GAMESHARE.md): the games other consoles share, downloading one with its progress, the consoles found, this console's shared games | driving a local HTTP API, a live progress page, `format` |

And in `examples/plugins/`, to copy into `plugins\`: [random_game](../examples/plugins/random_game/main.lua), the walkthrough's
plugin, and [hello](../examples/plugins/hello/main.lua), the API in one page (a ticking clock, a notification, a
counting task, a count saved across starts).

## Sharing a plugin

A plugin is its folder: zip it, and anyone can drop it into `plugins\`. Say in `lumen.about` what it does and give it
a version, so people can tell what they have. Keep secrets (API keys, passwords) out of `main.lua`; a plugin that
needs one can ask for it with a page and keep it with `lumen.store`.

To have one bundled with Lumen, open a pull request with it in `plugins\`, a line for it in the table above, and a
test in `tests/run_host.sh` if it does something the tests can drive on a PC.
