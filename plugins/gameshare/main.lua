-- gameshare: Game Share's UI. Game Share (../aurora-game-share) shares games between consoles on a LAN: each runs a
-- node that finds the others, lists their games and downloads a game folder from every console that has it at once.
-- On the console the node is a system DLL (ags.xex, loaded by DashLaunch), so it keeps sharing while a game runs; on
-- a PC it's agsd. This plugin only drives the node's control API (docs/API.md there), over HTTP on loopback, so a
-- download carries on whatever Lumen does.
--
-- api.txt in this folder, when it's there, names the API's address instead of http://127.0.0.1:49702.

local DEFAULT_API = "http://127.0.0.1:49702"
local PORT = 49702
local ACTIVE = { searching = true, downloading = true, verifying = true }

-- JSON, as much as the API sends: objects, arrays, strings, numbers, true, false, null.

local decode_value

local escapes = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b", f = "\f", n = "\n", r = "\r", t = "\t" }

local function skip(text, pos)
	return text:find("[^ \t\r\n]", pos) or #text + 1
end

local function decode_string(text, pos)
	local parts = {}
	pos = pos + 1
	while true do
		local stop = text:find('["\\]', pos)
		if not stop then
			error("a string doesn't end")
		end
		parts[#parts + 1] = text:sub(pos, stop - 1)
		if text:sub(stop, stop) == '"' then
			return table.concat(parts), stop + 1
		end
		local e = text:sub(stop + 1, stop + 1)
		if e == "u" then
			local hex = text:match("^%x%x%x%x", stop + 2)
			if not hex then
				error("a bad \\u escape")
			end
			parts[#parts + 1] = utf8.char(tonumber(hex, 16))
			pos = stop + 6
		elseif escapes[e] then
			parts[#parts + 1] = escapes[e]
			pos = stop + 2
		else
			error("a bad escape")
		end
	end
end

local function decode_list(text, pos, close, item)
	pos = skip(text, pos + 1)
	if text:sub(pos, pos) == close then
		return pos + 1
	end
	while true do
		pos = skip(text, item(pos))
		local c = text:sub(pos, pos)
		if c == close then
			return pos + 1
		elseif c ~= "," then
			error("expected ',' or '" .. close .. "' at " .. pos)
		end
		pos = skip(text, pos + 1)
	end
end

decode_value = function(text, pos)
	pos = skip(text, pos)
	local c = text:sub(pos, pos)
	if c == "{" then
		local object = {}
		pos = decode_list(text, pos, "}", function(at)
			if text:sub(at, at) ~= '"' then
				error("expected a key at " .. at)
			end
			local key
			key, at = decode_string(text, at)
			at = skip(text, at)
			if text:sub(at, at) ~= ":" then
				error("expected ':' at " .. at)
			end
			object[key], at = decode_value(text, at + 1)
			return at
		end)
		return object, pos
	elseif c == "[" then
		local array, n = {}, 0
		pos = decode_list(text, pos, "]", function(at)
			n = n + 1
			array[n], at = decode_value(text, at)
			return at
		end)
		return array, pos
	elseif c == '"' then
		return decode_string(text, pos)
	end
	if text:sub(pos, pos + 3) == "true" then
		return true, pos + 4
	elseif text:sub(pos, pos + 4) == "false" then
		return false, pos + 5
	elseif text:sub(pos, pos + 3) == "null" then
		return nil, pos + 4
	end
	local number = text:match("^-?%d+%.?%d*[eE]?[-+]?%d*", pos)
	if not number or number == "" then
		error("unexpected '" .. c .. "' at " .. pos)
	end
	return math.tointeger(tonumber(number)) or tonumber(number), pos + #number
end

local function json(text)
	local ok, value = pcall(decode_value, text or "", 1)
	if ok then
		return value
	end
	return nil, value
end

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

local base -- the address that answered last

local function addresses()
	local list = {}
	local file = io.open(lumen.join(PLUGIN.dir, "api.txt"), "rb")
	if file then
		local url = (file:read("l") or ""):match("^%s*(.-)/*%s*$")
		file:close()
		if url ~= "" then
			list[1] = url
		end
	end
	if not list[1] then
		list[1] = DEFAULT_API
		-- XNet may have no loopback: the node then listens on the LAN address too (http_bind=any in ags.ini).
		local address = lumen.address()
		if address and address ~= "127.0.0.1" and address ~= "0.0.0.0" then
			list[2] = ("http://%s:%d"):format(address, PORT)
		end
	end
	return list
end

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
		return nil, err, true
	end
	local data = json(response.body)
	if type(data) == "table" and data.error then
		return nil, tostring(data.error)
	elseif response.status ~= 200 or type(data) ~= "table" then
		return nil, "an answer Game Share doesn't give (status " .. response.status .. ")"
	end
	return data
end

-- Inside a task: the API's answer to path, trying each address until one answers. nil and why when none does.
local function call(path, form)
	if base then
		local data, err, unreachable = request(base, path, form)
		if not unreachable then
			return data, err
		end
		base = nil
	end
	for _, url in ipairs(addresses()) do
		local data, err, unreachable = request(url, path, form)
		if not unreachable then
			base = url
			return data, err
		end
	end
	return nil, "Game Share isn't running"
end

local function not_running(err)
	local how = lumen.platform == "xbox360" and "Install ags.xex as a DashLaunch plugin and restart the console"
		or "Start agsd (make in aurora-game-share, then build/agsd)"
	return { { label = err, detail = "trying again" }, how }
end

-- A page whose items build() makes, inside a task, again every every_ms while it's open.
local function live(page, every_ms, build)
	lumen.spawn(function()
		while page:is_open() do
			local items = build()
			if not page:is_open() then
				return
			end
			page:set_items(items)
			lumen.sleep(every_ms)
		end
	end)
end

-- Finished downloads

local watching = false

-- After a download: the library scanned again, and where the game is.
local function finished(d)
	lumen.rescan()
	local where = (d.path or ""):lower()
	for _, game in ipairs(lumen.games()) do
		local dir = (game.dir or ""):lower()
		if dir == where or dir:sub(1, #where + 1) == where .. lumen.sep then
			lumen.notify(d.title .. " downloaded")
			return
		end
	end
	local status = call("/api/status")
	lumen.notify(("%s downloaded: add %s in System > Game folders to see it"):format(d.title,
		status and status.share or "Game Share's folder"))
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
