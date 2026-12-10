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
	return { err }, 500
end

-- A page whose items build() makes, inside a task, again every every_ms while it's open, or as soon as build says.
local function live(page, every_ms, build)
	lumen.spawn(function()
		while page:is_open() do
			local items, again_ms = build()
			if not page:is_open() then
				return
			end
			page:set_items(items)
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
	if d.state == "idle" then
		return waiting > 0 and {} or { "Nothing is downloading" }
	elseif d.state == "searching" then
		return { { label = "Contacting consoles", detail = size(d.size) },
			{ label = "Stop download", action = act("/api/download/cancel", "Download stopped") } }
	elseif ACTIVE[d.state] then
		return {
			{ label = d.state == "verifying" and "Verifying" or ("Downloading: %d%%"):format(d.percent),
				detail = size(d.received) .. " of " .. size(d.size) },
			{ label = "Speed", detail = d.rate > 0 and size(d.rate) .. "/s" or "--" },
			{ label = "Time left", detail = duration(d.eta_s) },
			{ label = "Consoles sending", detail = tostring(d.seeders) },
			{ label = "Stop download", detail = waiting > 0 and "deletes what's come; the next starts" or
				"deletes what's come", action = act("/api/download/cancel", "Download stopped") },
		}
	elseif d.state == "done" then
		return { { label = "Downloaded", detail = size(d.size) }, { label = "Folder", detail = d.path },
			{ label = "Clear", action = act("/api/download/cancel") } }
	end
	return { { label = "Failed", detail = d.error },
		{ label = "Discard the partial download", action = act("/api/download/cancel", "Discarded") } }
end

-- The download, then those waiting their turn behind it.
local function download_page()
	local page = lumen.page({ title = "Download", items = { "Asking Game Share..." } })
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
		return items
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
	local page = lumen.page({ title = "Games on the network", items = { "Asking Game Share..." } })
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
				return { "No other console can be seen: is Game Share on there, and a PC's firewall letting it in?" }
			end
			return { "No other console is sharing a game this one hasn't got" }
		end
		return items
	end)
end

local function consoles_page()
	local page = lumen.page({ title = "Consoles on the network", items = { "Asking Game Share..." } })
	live(page, 3000, function()
		local data, err = call("/api/peers")
		if not data then
			return not_running(err)
		end
		local items = {}
		for _, peer in ipairs(data.peers) do
			items[#items + 1] = { label = peer.name, detail = peer.ip .. " · " .. count(peer.games, "game") }
		end
		if #items == 0 then
			return { "No other console found: is Game Share running on them?" }
		end
		return items
	end)
end

local function local_items(data)
	local items = {}
	for _, game in ipairs(by_title(data.games)) do
		items[#items + 1] = { label = game.title, detail = size(game.size) .. " · " .. count(game.files, "file") }
	end
	if #items == 0 then
		return { "Nothing shared yet: games are folders in Game Share's folder" }
	end
	return items
end

local function local_page()
	local page = lumen.page({ title = "My shared games", items = { "Asking Game Share..." } })
	lumen.spawn(function()
		local data, err = call("/api/local")
		if page:is_open() then
			page:set_items(data and local_items(data) or not_running(err))
		end
	end)
end

local function open()
	local page = lumen.page({ title = "Game Share", items = { "Asking Game Share..." } })
	live(page, 2000, function()
		local status, err = call("/api/status")
		if not status then
			return not_running(err)
		end
		page:set_title("Game Share · " .. status.name)
		local items = {}
		if status.download ~= "idle" then
			local d = call("/api/download")
			if d then
				local label = ({ done = "Downloaded: ", failed = "Failed: " })[d.state] or "Downloading: "
				local detail = d.state == "downloading" and ("%d%%"):format(d.percent) or d.state
				if (status.queued or 0) > 0 then
					detail = detail .. " · " .. status.queued .. " more waiting"
				end
				items[#items + 1] = { label = label .. (d.title or "?"), detail = detail, action = download_page }
			end
		end
		items[#items + 1] = { label = "Games on the network", action = network_page }
		items[#items + 1] = { label = "Consoles on the network", detail = tostring(status.peers),
			action = consoles_page }
		items[#items + 1] = { label = "My shared games", detail = tostring(status.games), action = local_page }
		items[#items + 1] = { label = "Rescan my shared games", detail = status.share, action = function()
			lumen.spawn(function()
				local data, why = call("/api/rescan", "")
				lumen.notify(data and "Sharing " .. count(#data.games, "game") or why)
			end)
		end }
		return items
	end)
end

lumen.about({ description = "Game Share's pages: the games other consoles on the LAN share, downloading them, and what this console shares", version = lumen.version, author = "Lumen" })

lumen.menu("Game Share", open)
