-- covers: fetches covers for the games that have none, from XboxUnity's community covers as archived on archive.org
-- in November 2023, into covers\<title ID>.jpg (or .png) beside lumen.xex, where Lumen looks for them. "Fetch covers"
-- on the home menu runs it. tools/fetch_covers.py does the same on a PC.
--
-- source.txt in this folder, when it's there, names another copy laid out the same way: <title ID>.json listing a
-- title's covers, and <title ID>/<cover ID>/front.png.

local SOURCE = "https://archive.org/download/xboxunity-covers-fulldump_202311/xboxunity-covers-fulldump"
-- Between requests, to be gentle with archive.org.
local PAUSE_MS = 250

local covers_dir = lumen.join(lumen.base, "covers")
local running = false
local page

local function source()
	local file = io.open(lumen.join(PLUGIN.dir, "source.txt"), "rb")
	if not file then
		return SOURCE
	end
	local url = (file:read("l") or ""):match("^%s*(.-)/*%s*$")
	file:close()
	return url ~= "" and url or SOURCE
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

-- Fetches one title's cover: true, or false and why.
local function fetch(base, title_id)
	local listing, err = lumen.http(base .. "/" .. title_id .. ".json")
	if not listing then
		return false, err
	elseif listing.status == 404 then
		return false, "no covers"
	elseif listing.status ~= 200 then
		return false, "status " .. listing.status
	end
	local cover = best_cover(listing.body)
	if not cover then
		return false, "no covers"
	end
	local download = lumen.join(covers_dir, title_id .. ".download")
	local response
	response, err = lumen.http(base .. "/" .. title_id .. "/" .. cover .. "/front.png", { to = download, timeout_ms = 60000 })
	if not response then
		return false, err
	elseif response.status ~= 200 then
		return false, "status " .. response.status
	end
	local ext = image_extension(download)
	if not ext then
		os.remove(download)
		return false, "not an image"
	end
	local final = lumen.join(covers_dir, title_id .. ext)
	os.remove(final)
	local ok
	ok, err = os.rename(download, final)
	if not ok then
		os.remove(download)
		return false, err
	end
	return true, "cover " .. cover
end

local function show(lines)
	if page and page:is_open() then
		page:set_items(lines)
	end
end

local function run()
	running = true
	local base = source()
	local ok, err = lumen.mkdir(covers_dir)
	if not ok then
		running = false
		lumen.notify("Covers: " .. err)
		return
	end
	-- Each title once, with the name the library shows it by.
	local titles, names = {}, {}
	for _, game in ipairs(lumen.games()) do
		if game.title_id and not names[game.title_id] then
			names[game.title_id] = game.name
			if not has_cover(game.title_id) then
				titles[#titles + 1] = game.title_id
			end
		end
	end
	local lines = { { label = "Fetching...", detail = "0 of " .. #titles } }
	local fetched, missing = 0, 0
	show(lines)
	for i, title_id in ipairs(titles) do
		local done, why = fetch(base, title_id)
		if done then
			fetched = fetched + 1
		else
			missing = missing + 1
		end
		lumen.log(title_id, names[title_id], done and "fetched" or "not fetched", why)
		lines[#lines + 1] = { label = names[title_id], detail = done and "fetched" or why }
		lines[1].detail = i .. " of " .. #titles
		show(lines)
		lumen.sleep(PAUSE_MS)
	end
	local summary = ("%d fetched, %d without one"):format(fetched, missing)
	lines[1] = { label = "Done: " .. summary, detail = "open Games again to see them" }
	show(lines)
	lumen.log("covers: " .. summary)
	lumen.notify("Covers: " .. summary)
	running = false
end

lumen.menu("Fetch covers", function()
	page = lumen.page({ title = "Covers", items = { running and "Fetching..." or "Starting..." } })
	if not running then
		lumen.spawn(run)
	end
end)
