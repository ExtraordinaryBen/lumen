-- gameshare: Game Share's UI (docs/GAMESHARE.md). Game Share shares games between the consoles on a LAN running
-- Lumen: each runs a node, inside Lumen while it runs, that finds the others, lists their games and downloads a game
-- folder from every console that has it at once. This plugin drives the node's control API (docs/gameshare/API.md)
-- over HTTP on loopback, at the address lumen.gameshare() gives.

local ACTIVE = { searching = true, downloading = true, verifying = true }

local json = require("json").decode

-- Text

local format = require("format")
local size, duration, count = format.size, format.duration, format.count

local function by_title(games)
	table.sort(games, function(a, b)
		return (a.title or ""):lower() < (b.title or ""):lower()
	end)
	return games
end

-- The control API

-- path's object, or nil and why. form, when given, is POSTed (id=...).
local function request(url, path, form)
	local options = { timeout_ms = 5000 }
	if form then
		options.method = "POST"
		options.body = form
		options.headers = { ["Content-Type"] = "application/x-www-form-urlencoded" }
	end
	local response, err = lumen.http(url .. path, options)
	if not response then
		return nil, "Game Share isn't answering: " .. err
	end
	local data = json(response.body)
	if type(data) == "table" and data.error then
		return nil, tostring(data.error)
	elseif response.status ~= 200 or type(data) ~= "table" then
		return nil, "an answer Game Share doesn't give (status " .. response.status .. ")"
	end
	return data
end

-- Inside a task: the API's answer to path, or nil and why: Game Share off, its node not running yet, or no answer.
local function call(path, form)
	local node, why = lumen.gameshare()
	if not node then
		return nil, why
	elseif not node.running then
		return nil, "Game Share is " .. node.state
	end
	return request(node.api, path, form)
end

-- A page's items while Game Share can't answer, and how soon to ask again.
local function not_running(err)
	return err, 500
end

-- Items put on a page, or the words it says instead when there are none.
local function show_items(page, items)
	if type(items) == "string" then
		page:set_empty(items)
		items = {}
	end
	page:set_items(items)
end

-- A page whose items build() makes, inside a task, again every every_ms while it's open, or as soon as build says.
local function live(page, every_ms, build)
	lumen.spawn(function()
		while page:is_open() do
			local items, again_ms = build()
			if not page:is_open() then
				return
			end
			show_items(page, items)
			lumen.sleep(again_ms or every_ms)
		end
	end)
end

-- Finished downloads: Lumen scans the games again and tells how a download ended, however it was started (the Game
-- Share page here, or On the network on the games), so this plugin doesn't.

-- The downloads waiting their turn, as items: A on one takes it out of the queue.
local function queue_items(queue)
	local items = {}
	for i, game in ipairs(queue) do
		local title = game.title or "a game"
		items[#items + 1] = { label = (i == 1 and "Next: " or "Then: ") .. title,
			detail = (game.size > 0 and size(game.size) .. " · " or "") .. "A takes it out", action = function()
				lumen.spawn(function()
					local _, why = call("/api/queue/remove", "id=" .. game.id)
					lumen.notify(why or title .. " taken out of the queue")
				end)
			end }
	end
	return items
end

-- Pages

-- What the download page shows of the download itself, on page; waiting, how many wait their turn behind it.
local function state_items(page, d, waiting)
	if d.title then
		page:set_title(d.title)
	end
	local function act(path, done)
		return function()
			lumen.spawn(function()
				local _, why = call(path, "")
				if why then
					lumen.notify(why)
				elseif done then
					lumen.notify(done)
				end
				page:close()
			end)
		end
	end
	-- Stopping deletes what may be gigabytes, so it's asked about.
	local function ask(title, buttons, done)
		return function()
			lumen.spawn(function()
				local dialog = lumen.dialog({ title = title, text = "What's here so far is deleted.", buttons = buttons })
				if dialog and dialog:wait() == 2 then
					act("/api/download/cancel", done)()
				end
			end)
		end
	end
	local name = d.title or "this game"
	local ask_stop = ask("Stop downloading " .. name .. "?", { "Keep downloading", "Stop" }, "Download stopped")
	if d.state == "idle" then
		return {}
	elseif d.state == "searching" then
		return { { label = "Looking for consoles that have it", detail = size(d.size) },
			{ label = "Stop download", action = ask_stop } }
	elseif ACTIVE[d.state] then
		return {
			{ label = d.state == "verifying" and "Checking what came" or ("Downloading: %d%%"):format(d.percent),
				detail = size(d.received) .. " of " .. size(d.size) },
			{ label = "Speed", detail = d.rate > 0 and size(d.rate) .. "/s" or "not known yet" },
			{ label = "Time left", detail = duration(d.eta_s) },
			{ label = "Consoles sending", detail = tostring(d.seeders) },
			{ label = "Stop download", detail = waiting > 0 and "deletes what's come; the next starts" or
				"deletes what's come", action = ask_stop },
		}
	elseif d.state == "done" then
		return { { label = "Downloaded", detail = size(d.size) }, { label = "Folder", detail = d.path },
			{ label = "Clear", action = act("/api/download/cancel") } }
	end
	return { { label = "Failed", detail = d.error },
		{ label = "Delete what came", action = ask("Delete what came of " .. name .. "?", { "Cancel", "Delete" }, "Deleted") } }
end

-- The download, then those waiting their turn behind it.
local function download_page()
	local page = lumen.page({ title = "Download", empty = "Asking Game Share..." })
	live(page, 1000, function()
		local d, err = call("/api/download")
		if not d then
			return not_running(err)
		end
		local waiting = (call("/api/queue") or { queue = {} }).queue
		local items = state_items(page, d, #waiting)
		for _, item in ipairs(queue_items(waiting)) do
			items[#items + 1] = item
		end
		return #items > 0 and items or "Nothing is downloading"
	end)
end

-- A game on the network: Download to this console, or Download next while a download runs, when it waits its turn.
-- busy, whether one ran as the list was made, until Game Share says whether one runs now.
local function confirm_page(game, busy)
	local page
	local function items()
		return {
			{ label = busy and "Download next" or "Download to this console", detail = busy and
				"after the download running" or size(game.size), action = function()
				lumen.spawn(function()
					local answer, err = call("/api/download/start", "id=" .. game.id)
					if err then
						return lumen.notify(err)
					end
					page:close()
					if answer.queued then
						lumen.notify(("%s waits its turn: %d ahead of it"):format(game.title, answer.queued))
					else
						download_page()
					end
				end)
			end },
			{ label = "Size", detail = size(game.size) },
			{ label = "Shared by", detail = count(game.seeders, "console") },
		}
	end
	page = lumen.page({ title = game.title, items = items() })
	lumen.spawn(function()
		local status = call("/api/status")
		if status and page:is_open() then
			busy = ACTIVE[status.download] or false
			page:set_items(items())
		end
	end)
end

local function network_page()
	local page = lumen.page({ title = "Games on the network", empty = "Asking Game Share..." })
	live(page, 3000, function()
		local data, err = call("/api/games")
		if not data then
			return not_running(err)
		end
		local waiting = {}
		for _, game in ipairs((call("/api/queue") or { queue = {} }).queue) do
			waiting[game.id] = true
		end
		local items = {}
		local busy = false
		for _, game in ipairs(data.games) do
			busy = busy or game.downloading
		end
		for _, game in ipairs(by_title(data.games)) do
			if game.downloading then
				items[#items + 1] = { label = game.title, detail = "downloading", action = download_page }
			elseif waiting[game.id] then
				items[#items + 1] = { label = game.title, detail = size(game.size) .. " · waiting to download",
					action = download_page }
			elseif not game["local"] and game.seeders > 0 then
				items[#items + 1] = { label = game.title, detail = size(game.size) .. " · " .. count(game.seeders,
					"console"), action = function() confirm_page(game, busy) end }
			end
		end
		if #items == 0 then
			local status = call("/api/status")
			if status and status.peers == 0 then
				return "No other console can be seen. Is Game Share on there, and a PC's firewall letting it in?"
			end
			return "No other console is sharing a game this one hasn't got."
		end
		return items
	end)
end

local SYSTEMS = { xbox360 = "Xbox 360", xbox = "Original Xbox", pc = "PC" }

local function consoles_page()
	local page = lumen.page({ title = "Consoles on the network", empty = "Asking Game Share..." })
	live(page, 3000, function()
		local data, err = call("/api/peers")
		if not data then
			return not_running(err)
		end
		local items = {}
		for _, peer in ipairs(data.peers) do
			-- What it runs on, which an older Lumen doesn't say.
			local system = SYSTEMS[peer.system]
			items[#items + 1] = { label = peer.name,
				detail = (system and system .. " · " or "") .. peer.ip .. " · " .. count(peer.games, "game") }
		end
		if #items == 0 then
			return "No other console can be seen. Is Game Share on there?"
		end
		return items
	end)
end

-- data's games, each once. An original Xbox game's package is shared as the files inside it too, for original Xboxes, and the
-- API lists those as a game of their own (boxed): its package's for_xbox says so instead.
local function shared_games(data)
	local games, boxed = {}, {}
	for _, game in ipairs(data.games) do
		if game.boxed then
			boxed[game.title] = true
		else
			games[#games + 1] = game
		end
	end
	for _, game in ipairs(games) do
		game.for_xbox = boxed[game.title]
	end
	return games
end

local function local_items(data)
	local items = {}
	for _, game in ipairs(by_title(shared_games(data))) do
		items[#items + 1] = { label = game.title, detail = size(game.size) .. " · " .. count(game.files, "file") ..
			(game.for_xbox and " · original Xbox too" or "") }
	end
	if #items == 0 then
		return "Nothing shared yet. The games in Menu > Games > Game folders are shared."
	end
	return items
end

local function local_page()
	local page = lumen.page({ title = "My shared games", empty = "Asking Game Share..." })
	lumen.spawn(function()
		local data, err = call("/api/local")
		if page:is_open() then
			show_items(page, data and local_items(data) or err)
		end
	end)
end

-- The rescan: the folders looked through again for games put there by hand, and how many are shared now.
local function rescan()
	lumen.spawn(function()
		local data, why = call("/api/rescan", "")
		lumen.notify(data and "Sharing " .. count(#shared_games(data), "game") or why)
	end)
end

lumen.about({ description = "Game Share's pages: the games other consoles on the LAN share, downloading them, and what this console shares", version = lumen.version, author = "Lumen" })

-- On Lumen's Game Share page (Menu > Game Share), which has its on/off, its name and where it downloads to; there while
-- it's on. The download is on the main screen and in the header.
lumen.menu("Games on the network", network_page, { area = "gameshare" })
lumen.menu("Consoles on the network", consoles_page, { area = "gameshare" })
lumen.menu("My shared games", local_page, { area = "gameshare" })
lumen.menu("Scan my shared games", rescan, { area = "gameshare" })
