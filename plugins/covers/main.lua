-- covers: fetches covers for the games that have none, from XboxUnity's community covers as archived on archive.org
-- in November 2023 or, for a title those have none for, from the pack in the GitHub repository
-- fuwamocoanon/xbox360-nxe-boxart (more titles, but half the size), into covers\<title ID>.jpg (or .png) beside
-- lumen.xex, where Lumen looks for them; and names the titles nothing else names (retail games, whose .xex is
-- encrypted) from the archive's listings. It runs by itself a few seconds after Lumen starts, after the games are scanned again, and as a disc goes in, unless the "Covers and names
-- online" setting is No; "Fetch covers" in Menu > Games runs it as well, and shows how it goes. tools/fetch_covers.py
-- fetches the covers on a PC.
--
-- source.txt in this folder, when it's there, names another copy laid out the same way: <title ID>.json listing a
-- title's covers, and <title ID>/<cover ID>/front.png. Its second line, when it has one, names another copy of the pack:
-- xdb/<title ID>.jpg for original Xbox games, x360/<the ID's first four digits>/<title ID>.jpg for the rest. Without a
-- second line no pack is asked, only the copy named.

local SOURCE = "https://archive.org/download/xboxunity-covers-fulldump_202311/xboxunity-covers-fulldump"
-- At one commit, so what's there can't change.
local PACK = "https://raw.githubusercontent.com/fuwamocoanon/xbox360-nxe-boxart/"
	.. "d66f3251189a768116e72b55324f13242c02de02/packs/OGArt"
-- Between requests, to be gentle with archive.org.
local PAUSE_MS = 250

-- After Lumen starts, so the console's network is up; and how long a title there are no covers for is left before
-- it's asked about again.
local START_MS = 5000
local MISS_DAYS = 30

local json = require("json")
local covers_dir = lumen.join(lumen.base, "covers")
local misses_path = lumen.join(covers_dir, "misses.txt")
local running = false
-- Asked to run again while running: the games changed meanwhile.
local again = false
local page

-- Where covers come from: the archive's copy, and the pack or nil.
local function sources()
	local file = io.open(lumen.join(PLUGIN.dir, "source.txt"), "rb")
	if not file then
		return SOURCE, PACK
	end
	local url = (file:read("l") or ""):match("^%s*(.-)/*%s*$")
	local pack = (file:read("l") or ""):match("^%s*(.-)/*%s*$")
	file:close()
	if url == "" then
		return SOURCE, pack ~= "" and pack or PACK
	end
	return url, pack ~= "" and pack or nil
end

local function has_cover(title_id)
	for _, ext in ipairs({ ".jpg", ".png" }) do
		local file = io.open(lumen.join(covers_dir, title_id .. ext), "rb")
		if file then
			file:close()
			return true
		end
	end
	return false
end

-- The best cover's ID in a title's listing, a JSON array of flat objects: official first, then the best rated, then
-- the newest.
local function best_cover(listing)
	local best, best_official, best_rating, best_date
	for object in listing:gmatch("%b{}") do
		local url = object:match('"url"%s*:%s*"([^"]*)"')
		local id = url and (url:gsub("\\/", "/")):match("(%d+)/*$")
		if id then
			local official = object:match('"official"%s*:%s*true') and 1 or 0
			local rating = tonumber(object:match('"rating"%s*:%s*"?([%d%.]+)')) or 0
			local date = object:match('"uploaddate"%s*:%s*"([^"]*)"') or ""
			local better = not best or official > best_official
				or (official == best_official and (rating > best_rating or (rating == best_rating and date > best_date)))
			if better then
				best, best_official, best_rating, best_date = id, official, rating, date
			end
		end
	end
	return best
end

-- The extension an image's first bytes say it has.
local function image_extension(path)
	local file = io.open(path, "rb")
	local head = file and file:read(8) or ""
	if file then
		file:close()
	end
	if head:sub(1, 3) == "\255\216\255" then
		return ".jpg"
	elseif head == "\137PNG\r\n\26\n" then
		return ".png"
	end
end

-- The titles these sources had no covers for when last asked, and when. The file's first line names the sources: one
-- written for others (or by an older Lumen, which asked only the archive) counts for nothing.
local function read_misses(asked)
	local misses = {}
	local file = io.open(misses_path, "rb")
	if file then
		if file:read("l") ~= asked then
			file:close()
			return misses
		end
		for line in file:lines() do
			local id, when = line:match("^(%x+) (%d+)")
			if id then
				misses[id] = tonumber(when)
			end
		end
		file:close()
	end
	return misses
end

local function write_misses(misses, asked)
	local file = io.open(misses_path, "wb")
	if file then
		file:write(asked, "\n")
		for id, when in pairs(misses) do
			file:write(id, " ", when, "\n")
		end
		file:close()
	end
end

-- The title's name in its listing, a JSON array of covers, each naming it.
local function listing_name(body)
	local covers = json.decode(body)
	local first = type(covers) == "table" and covers[1]
	return type(first) == "table" and type(first.name) == "string" and first.name ~= "" and first.name or nil
end

-- Downloads an image as the title's cover: true, or false and why ("no covers" when it isn't there).
local function download(url, title_id)
	local path = lumen.join(covers_dir, title_id .. ".download")
	local response, err = lumen.http(url, { to = path, timeout_ms = 60000 })
	if not response then
		return false, err
	elseif response.status == 404 then
		return false, "no covers"
	elseif response.status ~= 200 then
		return false, "status " .. response.status
	end
	local ext = image_extension(path)
	if not ext then
		os.remove(path)
		return false, "not an image"
	end
	local final = lumen.join(covers_dir, title_id .. ext)
	os.remove(final)
	local ok
	ok, err = os.rename(path, final)
	if not ok then
		os.remove(path)
		return false, err
	end
	return true
end

-- Fetches one title's cover from the pack: true, or false and why. The pack keeps original Xbox games apart, and a
-- game's kind doesn't always say it's one (a disc's), so the likelier folder is asked first, then the other.
local function fetch_from_pack(pack, title_id, original)
	local xbox = pack .. "/xdb/" .. title_id .. ".jpg"
	local xbox360 = pack .. "/x360/" .. title_id:sub(1, 4) .. "/" .. title_id .. ".jpg"
	local ok, err = download(original and xbox or xbox360, title_id)
	if not ok and err == "no covers" then
		ok, err = download(original and xbox360 or xbox, title_id)
	end
	return ok, ok and "from the pack" or err
end

-- Fetches one title's cover from the archive's copy, unless want_cover is false: true, or false and why; and the name
-- its listing gives.
local function fetch(base, title_id, want_cover)
	local listing, err = lumen.http(base .. "/" .. title_id .. ".json")
	if not listing then
		return false, err
	elseif listing.status == 404 then
		return false, "no covers"
	elseif listing.status ~= 200 then
		return false, "status " .. listing.status
	end
	local name = listing_name(listing.body)
	if want_cover == false then
		return false, "named", name
	end
	local cover = best_cover(listing.body)
	if not cover then
		return false, "no covers", name
	end
	local ok
	ok, err = download(base .. "/" .. title_id .. "/" .. cover .. "/front.png", title_id)
	return ok, ok and "cover " .. cover or err, name
end

local function show(lines)
	if page and page:is_open() then
		page:set_items(lines)
	end
end

-- Fetches what's missing: covers, and names for titles nothing names. auto, as it runs by itself, skips titles there
-- was lately nothing for, and only notifies when something came; asked for, it shows each title on its page.
local function run(auto)
	running = true
	local base, pack = sources()
	local asked = "# " .. base .. " " .. (pack or "")
	local ok, err = lumen.mkdir(covers_dir)
	if not ok then
		running = false
		if not auto then
			lumen.notify("Covers: " .. err)
		end
		return
	end
	local misses = read_misses(asked)
	local now = os.time()
	-- Each title once, with the name the library shows it by.
	local titles, names, want_cover, want_name, original = {}, {}, {}, {}, {}
	for _, game in ipairs(lumen.games()) do
		local id = game.title_id
		if id and not names[id] then
			names[id] = game.name
			want_cover[id] = not has_cover(id)
			want_name[id] = lumen.title(id) == nil
			original[id] = game.kind == "xbox" or game.kind == "xbe" or lumen.platform == "xbox"
			local recent_miss = misses[id] and now - misses[id] < MISS_DAYS * 86400
			if want_cover[id] and not (auto and recent_miss) or auto and want_name[id] and not recent_miss then
				titles[#titles + 1] = id
			end
		end
	end
	-- The games on the network too, for their covers on "On the network": not named, as they aren't this console's.
	for _, game in ipairs(lumen.network and lumen.network() or {}) do
		local id = game.title_id
		if id and not names[id] then
			names[id] = game.name
			want_cover[id] = not has_cover(id)
			original[id] = game.kind == "xbox" or game.kind == "xbe" or lumen.platform == "xbox"
			local recent_miss = misses[id] and now - misses[id] < MISS_DAYS * 86400
			if want_cover[id] and not (auto and recent_miss) then
				titles[#titles + 1] = id
			end
		end
	end
	local lines = { { label = "Fetching...", detail = "0 of " .. #titles } }
	local fetched, missing, named = 0, 0, 0
	if not auto then
		show(lines)
	end
	for i, title_id in ipairs(titles) do
		local done, why, name = fetch(base, title_id, want_cover[title_id])
		-- What the archive hasn't, the pack may have; a title is only a miss when both lack it. When the archive didn't
		-- answer, a run by itself leaves the title for next time, as its cover would be the better one.
		local lacking = why == "no covers" or why == "not an image"
		if pack and want_cover[title_id] and not done and (lacking or not auto) then
			local pack_why
			done, pack_why = fetch_from_pack(pack, title_id, original[title_id])
			if done or why == "no covers" then
				why = pack_why
			end
		end
		if name and want_name[title_id] and lumen.set_title(title_id, name) then
			lumen.log(title_id, "named", name)
			named = named + 1
		end
		-- Nothing anywhere for it: left a while before it's asked about again.
		if why == "no covers" then
			misses[title_id] = now
		elseif done then
			misses[title_id] = nil
		end
		if want_cover[title_id] then
			if done then
				fetched = fetched + 1
			else
				missing = missing + 1
			end
			lumen.log(title_id, names[title_id], done and "fetched" or "not fetched", why)
		end
		lines[#lines + 1] = { label = name or names[title_id], detail = done and "fetched" or why }
		lines[1].detail = i .. " of " .. #titles
		if not auto then
			show(lines)
		end
		lumen.sleep(PAUSE_MS)
	end
	write_misses(misses, asked)
	if fetched > 0 then
		lumen.art_changed()
	end
	local summary = ("%d fetched, %d without one"):format(fetched, missing)
	if named > 0 then
		summary = summary .. (", %d named"):format(named)
	end
	if #titles > 0 then
		lumen.log("covers: " .. summary)
	end
	if not auto then
		lines[1] = { label = "Done: " .. summary, detail = "the games show them" }
		show(lines)
		lumen.notify("Covers: " .. summary)
	elseif fetched + named > 0 then
		lumen.notify(("Covers: %d fetched%s"):format(fetched, named > 0 and (", %d game%s named"):format(named, named == 1 and "" or "s") or ""))
	end
	running = false
	if again then
		again = false
		lumen.spawn(run, true)
	end
end

-- By itself, unless the setting says not to.
local function auto()
	if lumen.setting("online") ~= "yes" then
		return
	end
	if running then
		again = true
	else
		lumen.spawn(run, true)
	end
end

lumen.about({ description = "Covers and names for games that have none, from XboxUnity's covers on archive.org, then a cover pack on GitHub", version = lumen.version, author = "Lumen" })

lumen.menu("Fetch covers", function()
	page = lumen.page({ title = "Fetch covers", items = { running and "Fetching..." or "Starting..." } })
	if not running then
		lumen.spawn(run, false)
	end
end, { area = "games" })
lumen.after(START_MS, auto)
lumen.on("library", auto)
lumen.on("disc", auto)
-- HTTPS fails while the clock is wrong, so what was asked for before it was put right is asked for again.
lumen.on("clock", auto)
lumen.on("network", auto)
