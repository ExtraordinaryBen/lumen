# Plugin cookbook

Recipes to copy into a plugin of your own. Each is a whole `main.lua` that works as it is, so the quickest start is
to drop one into `plugins\<name>\main.lua` and change it from there. [PLUGINS.md](PLUGINS.md) explains the API they
use, and how to try a plugin on a PC or send it to the console in seconds.

- [Fetching JSON from a web API](#fetching-json-from-a-web-api)
- [Keeping what you fetched](#keeping-what-you-fetched)
- [Downloading a file, with its progress](#downloading-a-file-with-its-progress)
- [A settings page for your plugin](#a-settings-page-for-your-plugin)
- [An action on every game](#an-action-on-every-game)
- [A picture beside a page](#a-picture-beside-a-page)
- [A page that updates while it's open](#a-page-that-updates-while-its-open)
- [A long job you can cancel](#a-long-job-you-can-cancel)
- [When a disc goes in](#when-a-disc-goes-in)
- [New games since last time](#new-games-since-last-time)
- [Names and covers from the internet](#names-and-covers-from-the-internet)
- [Waking a PC on the LAN](#waking-a-pc-on-the-lan)
- [A web page on the LAN](#a-web-page-on-the-lan)
- [Finding other machines on the LAN](#finding-other-machines-on-the-lan)
- [Files of your own](#files-of-your-own)

## Fetching JSON from a web API

Anything that waits for the network goes in a task. `lumen.http` waits there for the response while the dashboard
carries on; `json.decode` turns the body into tables. A plugin that fetches by itself checks the `online` setting
first, which players turn off to keep Lumen offline.

```lua
lumen.about({ description = "A random fact, fetched from the web", version = "1.0" })

local json = require("json")

local function fetch_fact()
	if lumen.setting("online") ~= "yes" then
		return nil, "Covers and names online is off in Settings"
	end
	local response, err = lumen.http("https://uselessfacts.jsph.pl/api/v2/facts/random?language=en", {
		headers = { Accept = "application/json" },
		timeout_ms = 10000,
	})
	if not response then
		return nil, err
	end
	if response.status ~= 200 then
		return nil, "the server said " .. response.status
	end
	local data, why = json.decode(response.body)
	if not data then
		return nil, "not JSON: " .. why
	end
	return data.text
end

lumen.menu("A random fact", function()
	local page = lumen.page({ title = "A random fact", items = { "Fetching..." } })
	lumen.spawn(function()
		local fact, err = fetch_fact()
		if page:is_open() then
			page:set_items({ fact or ("Couldn't fetch one: " .. err) })
		end
	end)
end)
```

The page opens at once with "Fetching...", and the task fills it in when the answer comes. `page:is_open()` checks
the player hasn't left meanwhile.

## Keeping what you fetched

Fetching every time a page opens is slow and hard on the server. `lumen.store` keeps the last answer and when it
came, so a page shows it at once and fetches again only once it's old. Here, the latest release of a project on
GitHub, checked at most every six hours:

```lua
lumen.about({ description = "The latest release of a GitHub project", version = "1.0" })

local json = require("json")

local REPO = "libsdl-org/SDL"
local MAX_AGE_S = 6 * 3600

-- The release as last fetched, from lumen.store: { name =, published =, fetched = <os.time()> }, or nil.
local function cached()
	return lumen.store.get("release")
end

-- Inside a task: fetches it again, keeping it; nil and why when it can't.
local function refresh()
	local response, err = lumen.http("https://api.github.com/repos/" .. REPO .. "/releases/latest", {
		headers = { Accept = "application/vnd.github+json" },
	})
	if not response or response.status ~= 200 then
		return nil, err or ("GitHub said " .. response.status)
	end
	local data = json.decode(response.body)
	if not data then
		return nil, "GitHub's answer wasn't JSON"
	end
	local release = { name = data.name or data.tag_name, published = data.published_at, fetched = os.time() }
	lumen.store.set("release", release)
	return release
end

local function items(release, note)
	if not release then
		return { note or "Not fetched yet" }
	end
	return {
		{ label = release.name or "?", detail = (release.published or ""):sub(1, 10) },
		{ label = "Checked", detail = os.date("%Y-%m-%d %H:%M", release.fetched) },
		note,
	}
end

lumen.menu("Latest " .. REPO, function()
	local release = cached()
	local page = lumen.page({ title = REPO, items = items(release) })
	if release and os.time() - release.fetched < MAX_AGE_S then
		return
	end
	lumen.spawn(function()
		local fresh, err = refresh()
		if page:is_open() then
			page:set_items(items(fresh or release, fresh == nil and ("Couldn't check: " .. err) or nil))
		end
	end)
end)
```

## Downloading a file, with its progress

`lumen.http` with `to` writes the body straight to a file, as `<file>.part` until it's all there, so a download of any
size never sits in memory. It doesn't report progress, so a second task watches the `.part` file grow and updates the
page.

```lua
lumen.about({ description = "Downloads a file, showing how far it's got", version = "1.0" })

local format = require("format")

local URL = "https://proof.ovh.net/files/10Mb.dat"   -- a 10 MB test file
local FOLDER = lumen.join(lumen.base, "downloads")

-- The size of name in folder so far, or 0.
local function size_of(folder, name)
	for _, entry in ipairs(lumen.list(folder) or {}) do
		if entry.name == name then
			return entry.size or 0
		end
	end
	return 0
end

lumen.menu("Download a test file", function()
	lumen.mkdir(FOLDER)
	local file = lumen.join(FOLDER, "test.bin")
	local page = lumen.page({ title = "Downloading", items = { "Starting..." } })
	local started = lumen.now()
	local download = lumen.spawn(function()
		local response, err = lumen.http(URL, { to = file, timeout_ms = 10 * 60 * 1000 })
		local done = response and response.status == 200
		if page:is_open() then
			page:set_items({
				done and ("Done: " .. format.size(size_of(FOLDER, "test.bin"))) or ("Failed: " .. (err or response.status)),
				{ label = "In", detail = format.duration((lumen.now() - started) / 1000) },
			})
		end
	end)
	-- Watching the part file, until the download ends.
	lumen.spawn(function()
		while download:running() and page:is_open() do
			page:set_items({ { label = "Downloaded", detail = format.size(size_of(FOLDER, "test.bin.part")) } })
			lumen.sleep(500)
		end
	end)
end)
```

To cancel a download, cancel its task (`download:cancel()`); the request is dropped and the part file left behind,
which the next download of the same file replaces.

## A settings page for your plugin

`lumen.settings` lists what a plugin lets the player choose, and Lumen makes the page: Menu > Plugins > Manage plugins > your plugin
> Settings, or `lumen.open_settings()` from your own menu. A on a setting goes through its choices, turns a switch over,
or asks for text with the keyboard; each is saved with `lumen.store` under its key, and read back through the table
`lumen.settings` returns:

```lua
lumen.about({ description = "A plugin with settings of its own", version = "1.0" })

local settings = lumen.settings({
	{ key = "enabled", label = "Turned on", default = true },
	{ key = "every", label = "Check every", choices = { "5 minutes", "hour", "day" }, default = "hour" },
	{ key = "name", label = "Your name", default = "", max = 32 },
}, function(key, value)
	lumen.log(key .. " is now " .. tostring(value))
end)

lumen.menu("My plugin", function()
	lumen.page({ title = "My plugin", items = {
		{ label = "Hello", detail = settings.name ~= "" and settings.name or "(no name yet)" },
		{ label = "Checks", detail = settings.enabled and ("every " .. settings.every) or "off" },
		{ label = "Settings", action = function() lumen.open_settings() end },
	} })
end)
```

Elsewhere in the plugin, `settings.every` is the value now; `settings.every = "day"` sets it, as the page would.

## An action on every game

`lumen.game_action` puts an item on a game's page, which Y on a game opens. This one opens the game's folder size on
a page of its own, and, for games with a title ID, offers to search for it online:

```lua
lumen.about({ description = "Adds Size and Title ID to each game's page", version = "1.0" })

-- The bytes in a folder and every folder in it, a level at a time so it doesn't stall a frame.
local function folder_bytes(dir)
	local total, folders = 0, { dir }
	while #folders > 0 do
		local here = table.remove(folders)
		for _, entry in ipairs(lumen.list(here) or {}) do
			if entry.dir then
				folders[#folders + 1] = lumen.join(here, entry.name)
			else
				total = total + entry.size
			end
		end
		lumen.sleep(0)
	end
	return total
end

lumen.game_action("How big is it?", function(game)
	local page = lumen.page({ title = game.name, items = { "Adding up..." } })
	lumen.spawn(function()
		local bytes = folder_bytes(game.dir)
		if page:is_open() then
			page:set_items({ { label = "Its folder", detail = require("format").size(bytes) }, game.dir })
		end
	end)
end)

-- Only games with a title ID have it, and it shows the ID beside it.
lumen.game_action("Title ID", function(game)
	lumen.notify(game.name .. " is " .. game.title_id)
end, function(game)
	return game.title_id
end)
```

## A picture beside a page

A page can show a picture beside its list: an item's `image` while it's selected, else the page's. Paths are in the
plugin's folder unless they say otherwise, so a plugin can bring its own or fetch one first:

```lua
lumen.about({ description = "Shows the covers Lumen has", version = "1.0" })

lumen.menu("Covers", function()
	local items = {}
	for _, game in ipairs(lumen.games()) do
		if game.title_id then
			for _, ext in ipairs({ ".jpg", ".png" }) do
				local path = lumen.join(lumen.base, "covers", game.title_id .. ext)
				local file = io.open(path, "rb")
				if file then
					file:close()
					items[#items + 1] = { label = game.name, detail = game.title_id, image = path }
					break
				end
			end
		end
	end
	lumen.page({ title = "Covers", items = items, empty = "No covers in covers\\ yet." })
end)
```

Lumen makes each picture smaller on a thread of its own the first time it's shown, and keeps it, so any size will do.

## A page that updates while it's open

A timer refreshes the page, and stops when the page closes, so it costs nothing once the player has gone back.
`on_back` is the place to stop it; checking `page:is_open()` in the timer covers a page closed any other way.

```lua
lumen.about({ description = "A clock, and how long Lumen has been running", version = "1.0" })

local started = lumen.now()

lumen.menu("Clock", function()
	local timer
	local page = lumen.page({
		title = "Clock",
		on_back = function()
			timer:cancel()
		end,
	})
	local function update()
		page:set_items({
			{ label = "Time", detail = os.date("%H:%M:%S") },
			{ label = "Date", detail = os.date("%A %d %B %Y") },
			{ label = "Lumen running for", detail = require("format").duration((lumen.now() - started) / 1000) },
		})
	end
	update()
	timer = lumen.every(1000, function()
		if page:is_open() then
			update()
		else
			timer:cancel()
		end
	end)
end)
```

## A long job you can cancel

Work through a long list a little at a time, `lumen.sleep(0)` between pieces so each frame gets a turn, and let B
stop it. Here, adding up the size of every game's folder:

```lua
lumen.about({ description = "How much space the games take", version = "1.0" })

local format = require("format")

-- The size of everything under path, waiting a frame after each folder.
local function folder_size(path)
	local total = 0
	for _, entry in ipairs(lumen.list(path) or {}) do
		local full = lumen.join(path, entry.name)
		if entry.dir then
			total = total + folder_size(full)
		else
			total = total + (entry.size or 0)
		end
	end
	lumen.sleep(0)
	return total
end

lumen.menu("Space used by games", function()
	local job
	local page = lumen.page({
		title = "Space used by games",
		items = { "Adding up..." },
		on_back = function()
			job:cancel()
		end,
	})
	job = lumen.spawn(function()
		local rows, total = {}, 0
		for _, game in ipairs(lumen.games()) do
			if game.kind ~= "disc" and game.dir then
				local bytes = folder_size(game.dir)
				total = total + bytes
				rows[#rows + 1] = { label = game.name, detail = format.size(bytes), bytes = bytes }
				page:set_items({ { label = "So far", detail = format.size(total) }, table.unpack(rows) })
			end
		end
		-- The biggest first, by bytes: the size's text wouldn't sort ("9.0 MB" after "10.0 GB").
		table.sort(rows, function(a, b) return a.bytes > b.bytes end)
		page:set_items({ { label = "All games", detail = format.size(total) }, table.unpack(rows) })
	end)
end)
```

## When a disc goes in

`lumen.on("disc", fn)` runs `fn` whenever what's in the drive changes; `lumen.disc()` says what's there now.

```lua
lumen.about({ description = "Says what goes in the disc drive", version = "1.0" })

-- The game in the drive is in the library too, kind "disc", with its name from the disc.
local function disc_game()
	for _, game in ipairs(lumen.games()) do
		if game.kind == "disc" then
			return game
		end
	end
end

lumen.on("disc", function()
	local disc = lumen.disc()
	if not disc then
		return
	end
	if disc.kind == "xbox360" or disc.kind == "xbox" then
		local game = disc_game()
		lumen.notify("In the drive: " .. (game and game.name or "a game"))
	elseif disc.kind == "audio" then
		lumen.notify("A music CD, " .. (disc.tracks or "?") .. " tracks")
	end
end)
```

A music CD's `disc_id` and `toc` are what MusicBrainz looks it up by; the bundled cdinfo plugin does that and gives
the CD its names with `lumen.set_disc_info`.

## New games since last time

`lumen.store` keeps the paths of the games seen last time, so it can say what's new. Lumen shows the games from its
database at start and finds new ones when it scans (at start when Settings says so, after a download, or from Settings
> Scan for games), and `lumen.on("library")` hears each scan.

```lua
lumen.about({ description = "Says which games are new since last time", version = "1.0" })

local function check()
	local seen = {}
	for _, path in ipairs(lumen.store.get("seen", {})) do
		seen[path] = true
	end
	local first_time = next(seen) == nil
	local paths, new = {}, {}
	for _, game in ipairs(lumen.games()) do
		if game.kind ~= "disc" then
			paths[#paths + 1] = game.path
			if not seen[game.path] then
				new[#new + 1] = game.name
			end
		end
	end
	lumen.store.set("seen", paths)
	if not first_time and #new > 0 then
		lumen.notify(#new == 1 and ("New: " .. new[1]) or (#new .. " new games, " .. new[1] .. " among them"))
	end
end

lumen.after(3000, check)
lumen.on("library", check)
```

## Names and covers from the internet

A plugin can give a title its name (`lumen.set_title`) and a game its cover: a JPEG or PNG written to
`covers\<title ID>.jpg` beside `lumen.xex`, then `lumen.art_changed()` so the games look again. This outline fetches
both from a made-up service at `example.com`; the bundled covers plugin is the full, real version.

```lua
lumen.about({ description = "Names and covers from a web service", version = "1.0" })

local json = require("json")

local SERVICE = "https://example.com/titles/"   -- answers /<title ID>.json with { name =, cover = <url> }
local COVERS = lumen.join(lumen.base, "covers")

local function fetch(title_id)
	local response = lumen.http(SERVICE .. title_id .. ".json")
	local info = response and response.status == 200 and json.decode(response.body)
	if not info then
		return
	end
	if info.name and not lumen.title(title_id) then
		lumen.set_title(title_id, info.name)
	end
	if info.cover then
		lumen.mkdir(COVERS)
		local cover = lumen.http(info.cover, { to = lumen.join(COVERS, title_id .. ".jpg") })
		if cover and cover.status == 200 then
			lumen.art_changed()
		end
	end
end

lumen.after(5000, function()
	if lumen.setting("online") ~= "yes" then
		return
	end
	lumen.spawn(function()
		for _, game in ipairs(lumen.games()) do
			if game.title_id then
				fetch(game.title_id)
			end
		end
	end)
end)
```

## Waking a PC on the LAN

A Wake-on-LAN packet is six bytes of `FF` then the PC's MAC address sixteen times, broadcast over UDP. The MAC is
asked for once with the on-screen keyboard and kept.

```lua
lumen.about({ description = "Wakes a PC on the LAN", version = "1.0" })

local socket = require("socket")

-- "aa:bb:cc:dd:ee:ff" (or with dashes) as six bytes, or nil.
local function mac_bytes(text)
	local hex = (text or ""):gsub("[:%-%s]", "")
	if not hex:match("^%x%x%x%x%x%x%x%x%x%x%x%x$") then
		return nil
	end
	return (hex:gsub("%x%x", function(pair) return string.char(tonumber(pair, 16)) end))
end

local function wake(mac)
	local packet = string.rep("\255", 6) .. string.rep(mac, 16)
	local udp = socket.udp()
	udp:setsockname("*", 0)   -- bound first, or broadcasting is refused
	udp:setoption("broadcast", true)
	local sent, err = udp:sendto(packet, "255.255.255.255", 9)
	udp:close()
	return sent, err
end

lumen.menu("Wake my PC", function()
	lumen.spawn(function()
		local mac = mac_bytes(lumen.store.get("mac"))
		if not mac then
			local text = lumen.ask("Your PC's MAC address (aa:bb:cc:dd:ee:ff)", "", 17)
			mac = mac_bytes(text)
			if not mac then
				return lumen.notify(text and "That isn't a MAC address" or "Not woken")
			end
			lumen.store.set("mac", text)
		end
		local sent, err = wake(mac)
		lumen.notify(sent and "Wake-up sent" or ("Couldn't send it: " .. err))
	end)
end)
```

To change the address later, add a settings item that asks again (see the settings recipe), or remove it with
`lumen.store.remove("mac")`.

## A web page on the LAN

A plugin can be a small web server: a TCP socket listening in a task, each request answered without blocking. This
one serves the games list, so a phone on the LAN can see what's on the console at `http://<console's address>:8080`.

```lua
lumen.about({ description = "The games list as a web page on the LAN", version = "1.0" })

local socket = require("socket")

local PORT = 8080

local function escape(text)
	return (tostring(text):gsub("[&<>\"]", { ["&"] = "&amp;", ["<"] = "&lt;", [">"] = "&gt;", ['"'] = "&quot;" }))
end

local function page_html()
	local rows = {}
	for _, game in ipairs(lumen.games()) do
		rows[#rows + 1] = "<li>" .. escape(game.name) .. " <small>" .. escape(game.kind) .. "</small></li>"
	end
	return "<!doctype html><meta name=viewport content='width=device-width'><title>Lumen</title>"
		.. "<h1>Games on " .. escape(lumen.address() or "the console") .. "</h1><ul>" .. table.concat(rows) .. "</ul>"
end

-- One connection: its request read, the page sent, closed. In a task of its own, so a slow phone holds up nothing.
local function serve(client)
	client:settimeout(0)
	local request = ""
	local deadline = lumen.now() + 5000
	while not request:find("\r\n\r\n", 1, true) and lumen.now() < deadline do
		local data, err, partial = client:receive(1024)
		request = request .. (data or partial or "")
		if err == "closed" then
			break
		end
		lumen.sleep(10)
	end
	local body = page_html()
	local reply = "HTTP/1.0 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " .. #body
		.. "\r\nConnection: close\r\n\r\n" .. body
	local sent = 1
	while sent <= #reply and lumen.now() < deadline do
		local last, err, partial_last = client:send(reply, sent)
		sent = (last or partial_last or sent - 1) + 1
		if err == "closed" then
			break
		end
		if sent <= #reply then
			lumen.sleep(10)
		end
	end
	client:close()
end

lumen.spawn(function()
	local server, err = socket.bind("*", PORT)
	if not server then
		return lumen.log("can't listen on port " .. PORT .. ": " .. err)
	end
	server:settimeout(0)
	lumen.log("serving the games list on port " .. PORT)
	while true do
		local client = server:accept()
		if client then
			lumen.spawn(serve, client)
		else
			lumen.sleep(50)
		end
	end
end)
```

Anyone on the LAN can open it, so serve only what's fine for them to see, and think twice before adding anything that
changes the console (starting a game, deleting files) without a password.

## Finding other machines on the LAN

A UDP broadcast reaches every machine on the LAN, and each that's listening can answer. This sends "who's there?"
and lists the answers for two seconds; anything on your network that answers on the same port shows up (a small
Python script on a PC will do, below).

```lua
lumen.about({ description = "Finds machines on the LAN that answer a broadcast", version = "1.0" })

local socket = require("socket")

local PORT = 49820

lumen.menu("Who's on the LAN?", function()
	local page = lumen.page({ title = "Who's on the LAN?", items = { "Asking..." } })
	lumen.spawn(function()
		local udp = socket.udp()
		udp:setsockname("*", 0)
		udp:setoption("broadcast", true)
		udp:settimeout(0)
		udp:sendto("lumen: who's there?", "255.255.255.255", PORT)
		local found = {}
		local deadline = lumen.now() + 2000
		while lumen.now() < deadline do
			local data, ip = udp:receivefrom()
			if data then
				found[#found + 1] = { label = data, detail = ip }
				page:set_items(found)
			else
				lumen.sleep(20)
			end
		end
		udp:close()
		if #found == 0 then
			page:set_items({ "Nothing answered" })
		end
	end)
end)
```

The PC's side, answering with its name:

```python
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("", 49820))
while True:
    data, address = s.recvfrom(1024)
    s.sendto(socket.gethostname().encode(), address)
```

## Files of your own

A plugin's folder is its own: `PLUGIN.dir`. Keep data files there, and split a big plugin into files, loaded with
`dofile` (which runs a file and gives back what it returns). `require` looks in Lumen's `lib\` only, for modules
shared between plugins.

```lua
-- plugins\big_plugin\main.lua
lumen.about({ description = "A plugin in more than one file", version = "1.0" })

local util = dofile(lumen.join(PLUGIN.dir, "util.lua"))

-- A text file beside main.lua, one line each, read once at start.
local function read_lines(name)
	local lines = {}
	local file = io.open(lumen.join(PLUGIN.dir, name), "r")
	if file then
		for line in file:lines() do
			lines[#lines + 1] = line
		end
		file:close()
	end
	return lines
end

lumen.menu("Quotes", function()
	local quotes = read_lines("quotes.txt")
	lumen.page({ title = "Quotes", items = { util.pick(quotes) or "No quotes.txt" } })
end)
```

```lua
-- plugins\big_plugin\util.lua
local util = {}

function util.pick(list)
	return #list > 0 and list[math.random(#list)] or nil
end

return util
```

For values that change, `lumen.store` is simpler than a file: it's saved safely for you, and survives the plugin's
folder being replaced by a newer version.
