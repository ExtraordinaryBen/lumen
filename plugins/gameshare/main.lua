-- gameshare: Game Share's UI (docs/GAMESHARE.md). Game Share shares games between the consoles on a LAN running
-- Lumen: each runs a node, inside Lumen while it runs, that finds the others, lists their games and downloads a game
-- folder from every console that has it at once. This plugin drives the node's control API (docs/gameshare/API.md)
-- over HTTP on loopback, at the address lumen.gameshare() gives.

local ACTIVE = { searching = true, downloading = true, verifying = true }

local json = require("json").decode

-- Text

local function size(bytes)
	bytes = bytes or 0
	if bytes < 1024 then
		return ("%d B"):format(bytes)
	elseif bytes < 1024 * 1024 then
		return ("%.1f KB"):format(bytes / 1024)
	elseif bytes < 1024 * 1024 * 1024 then
		return ("%.1f MB"):format(bytes / (1024 * 1024))
	end
	return ("%.2f GB"):format(bytes / (1024 * 1024 * 1024))
end

local function duration(seconds)
	if not seconds then
		return "--"
	elseif seconds < 60 then
		return ("%ds"):format(seconds)
	elseif seconds < 3600 then
		return ("%dm %ds"):format(seconds // 60, seconds % 60)
	end
	return ("%dh %dm"):format(seconds // 3600, seconds % 3600 // 60)
end

local function count(n, word)
	return ("%d %s%s"):format(n or 0, word, n == 1 and "" or "s")
end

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

-- Finished downloads

local watching = false

-- After a download: the library scanned again, and where the game is: a folder game's folder, or a content package's
-- <title ID>\<type> folder, which holds the packages the library lists.
local function finished(d)
	lumen.rescan()
	local where = (d.path or ""):lower()
	local function inside(path)
		return path == where or path:sub(1, #where + 1) == where .. lumen.sep
	end
	for _, game in ipairs(lumen.games()) do
		if inside((game.dir or ""):lower()) or inside((game.path or ""):lower()) then
			lumen.notify(d.title .. " downloaded")
			return
		end
	end
	local node = lumen.gameshare()
	lumen.notify(("%s downloaded: add %s in System > Game folders to see it"):format(d.title,
		node and node.folder or "Game Share's folder"))
end

-- Follows the download until it ends, telling how it ended, whichever page is open. A download that had ended before
-- Lumen started isn't told again.
local function watch()
	if watching then
		return
	end
	watching = true
	lumen.spawn(function()
		local seen = false
		while true do
			local d = call("/api/download")
			if not d then
				break
			elseif ACTIVE[d.state] then
				seen = true
			elseif seen and d.state == "done" then
				lumen.log("downloaded", d.title, d.path)
				finished(d)
				break
			elseif seen and d.state == "failed" then
				lumen.log("download failed", d.title, d.error)
				lumen.notify(("%s failed: %s"):format(d.title, d.error))
				break
			else
				break
			end
			lumen.sleep(2000)
		end
		watching = false
	end)
end

-- Pages

local function download_page()
	local page = lumen.page({ title = "Download", items = { "Asking Game Share..." } })
	live(page, 1000, function()
		local d, err = call("/api/download")
		if not d then
			return not_running(err)
		end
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
			return { "Nothing is downloading" }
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
				{ label = "Stop download", detail = "deletes what's come", action = act("/api/download/cancel",
					"Download stopped") },
			}
		elseif d.state == "done" then
			return { { label = "Downloaded", detail = size(d.size) }, { label = "Folder", detail = d.path },
				{ label = "Clear", action = act("/api/download/cancel") } }
		end
		return { { label = "Failed", detail = d.error },
			{ label = "Discard the partial download", action = act("/api/download/cancel", "Discarded") } }
	end)
end

local function confirm_page(game)
	local page
	page = lumen.page({
		title = game.title,
		items = {
			{ label = "Download to this console", detail = size(game.size), action = function()
				lumen.spawn(function()
					local _, err = call("/api/download/start", "id=" .. game.id)
					if err then
						return lumen.notify(err)
					end
					page:close()
					watch()
					download_page()
				end)
			end },
			{ label = "Shared by", detail = count(game.seeders, "console") },
		},
	})
end

local function network_page()
	local page = lumen.page({ title = "Games on the network", items = { "Asking Game Share..." } })
	live(page, 3000, function()
		local data, err = call("/api/games")
		if not data then
			return not_running(err)
		end
		local items = {}
		for _, game in ipairs(by_title(data.games)) do
			if game.downloading then
				items[#items + 1] = { label = game.title, detail = "downloading", action = download_page }
			elseif not game["local"] and game.seeders > 0 then
				items[#items + 1] = { label = game.title, detail = size(game.size) .. " · " .. count(game.seeders,
					"console"), action = function() confirm_page(game) end }
			end
		end
		if #items == 0 then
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
				if ACTIVE[d.state] then
					watch()
				end
				local label = ({ done = "Downloaded: ", failed = "Failed: " })[d.state] or "Downloading: "
				local detail = d.state == "downloading" and ("%d%%"):format(d.percent) or d.state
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

lumen.menu("Game Share", open)
-- A download left running from before Lumen started is followed too.
lumen.after(2000, watch)
