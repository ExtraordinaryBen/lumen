-- homebrew: finds, installs, updates, starts and removes Xbox 360 homebrew, Menu > Games > Get homebrew, from Lumen's own
-- list (list.json beside this file, which tools/make_homebrew_list.py writes) and xenosworks' catalogue
-- (https://github.com/xenosworks/homebrew-app-catalogue). The catalogue is signed; the list came with Lumen. Both
-- have the SHA-256 of each package and of each file in it: all are checked here before anything is put in place. An app
-- goes in hdd:\Apps\<id> with an app.json, the receipt xenosworks' own Homebrew App Store writes, so each knows what the
-- other installed.
--
-- source.txt beside this file, if there is one, names another catalogue's URL (its signature is at the same with .sig
-- added), and key.pem holds the public key its signature is checked with.

local format = require("format")
local json = require("json")

local CATALOGUE = "https://xenosworks.github.io/homebrew-app-catalogue/catalogue.json"
local FORMAT = 1
-- Whoever signs the catalogue; others' apps are asked about before they're installed.
local MAINTAINER = "xenosworks"
local MAX_CATALOGUE_BYTES = 4 * 1024 * 1024
-- A large package on a slow line; one that stops coming ends long before.
local DOWNLOAD_MS = 60 * 60 * 1000

local here = lumen.join(lumen.base, "plugins", "homebrew")
-- The catalogue as last fetched, screenshots, and a package while it downloads.
local work = lumen.join(lumen.base, "homebrew")
local apps_dir = lumen.platform == "xbox360" and "hdd:\\Apps" or lumen.join(lumen.base, "games")

-- The apps on the page, and the URL their catalogue's pictures are beside.
local page, apps, shots_base
local busy = false
-- Whether a task is fetching screenshots.
local fetching = false

lumen.about({ description = "Finds, installs and updates Xbox 360 homebrew from Lumen's list and xenosworks' catalogue",
	version = lumen.version, author = "Lumen" })

-- The catalogue has Xbox 360 programs only.
if lumen.platform == "xbox" then
	return
end

local function read(path)
	local file = io.open(path, "rb")
	if not file then
		return nil
	end
	local data = file:read("a")
	file:close()
	return data
end

-- Written as .part first, so one cut short isn't taken for the whole.
local function write(path, data)
	local file, err = io.open(path .. ".part", "wb")
	if not file then
		return nil, err
	end
	local ok = file:write(data)
	ok = file:close() and ok
	os.remove(path)
	if not ok or not os.rename(path .. ".part", path) then
		os.remove(path .. ".part")
		return nil, "can't write " .. path
	end
	return true
end

local function source()
	local line = (read(lumen.join(here, "source.txt")) or ""):match("^%s*(%S+)")
	return line or CATALOGUE
end

-- The catalogue

local function is_text(value)
	return type(value) == "string" and value ~= ""
end

local function is_whole(value)
	return math.type(value) == "integer" and value >= 0
end

local function is_hash(value)
	return type(value) == "string" and #value == 64 and not value:find("%X")
end

-- A path in an app's folder: names with nothing in them that leads out of it. lumen.unzip checks again.
local function is_path(value)
	if type(value) ~= "string" or value == "" or #value > 200 or value:find("[%c\\:*?\"<>|]") then
		return false
	end
	for name in (value .. "/"):gmatch("([^/]*)/") do
		if name == "" or name:sub(-1) == "." or #name > 37 then
			return false
		end
	end
	return true
end

local function is_app(app)
	if type(app) ~= "table" or type(app.id) ~= "string" or not app.id:find("^[a-z0-9][a-z0-9-]*$") or #app.id > 37 then
		return false
	end
	local package = app.package
	if not (is_text(app.name) and is_text(app.author) and is_text(app.version) and is_whole(app.version_number) and
		is_path(app.launch) and type(app.files) == "table" and #app.files > 0 and type(package) == "table" and
		is_text(package.url) and package.url:find("^https?://") and is_whole(package.size) and is_hash(package.sha256)) then
		return false
	end
	-- A signed catalogue fetched over HTTPS has no reason to send anyone elsewhere.
	if source():find("^https:") and not package.url:find("^https:") then
		return false
	end
	-- One that isn't a zip or 7z is the app's one file as it is.
	if package.bare and (#app.files ~= 1 or app.files[1].path ~= app.launch) then
		return false
	end
	local launches = false
	for _, file in ipairs(app.files) do
		if type(file) ~= "table" or not is_path(file.path) or not is_whole(file.size) or not is_hash(file.sha256) or
			not (file.from == nil or is_text(file.from)) then
			return false
		end
		launches = launches or file.path == app.launch
	end
	return launches
end

-- The list or catalogue in data: nil and why when it isn't one.
local function parse(data)
	local list = json.decode(data)
	if type(list) ~= "table" or list.format ~= FORMAT or not is_whole(list.serial) or type(list.apps) ~= "table" then
		return nil, "it's not a catalogue this version of Lumen reads"
	end
	local names, order = {}, {}
	for i, category in ipairs(type(list.categories) == "table" and list.categories or {}) do
		if type(category) == "table" and is_text(category.id) and is_text(category.name) then
			names[category.id], order[category.id] = category.name, i
		end
	end
	local url = is_text(list.url) and list.url or source()
	local found, ids = {}, {}
	for _, app in ipairs(list.apps) do
		if is_app(app) and not ids[app.id] then
			ids[app.id] = true
			app.category_name = names[app.category] or "Other"
			app.catalogue, app.serial = url, list.serial
			found[#found + 1] = app
		else
			lumen.log("an app in the catalogue isn't as it should be, and is left out:", type(app) == "table" and app.id)
		end
	end
	return { url = url, serial = list.serial, apps = found, order = order }
end

-- The catalogue in data, once its signature is the key's.
local function parse_signed(data, signature)
	local key = read(lumen.join(here, "key.pem"))
	if not key then
		return nil, "the plugin's key.pem is missing"
	end
	local ok, err = lumen.verify(data, signature, key)
	if not ok then
		return nil, err
	end
	return parse(data)
end

-- The list that comes with Lumen, or nil.
local function read_own()
	local data = read(lumen.join(here, "list.json"))
	if not data then
		return nil
	end
	local list, err = parse(data)
	if not list then
		lumen.log("list.json:", err)
		return nil
	end
	for _, app in ipairs(list.apps) do
		app.own = true
	end
	return list
end

-- Both lists' apps in one, by category in the order of Lumen's list. One in both is the catalogue's, as that's the newer.
local function merge(list, own)
	local all, ids = {}, {}
	for _, from in ipairs({ list or false, own or false }) do
		for _, app in ipairs(from and from.apps or {}) do
			if not ids[app.id] then
				ids[app.id] = true
				app.order = own and own.order[app.category] or 50 + (from.order[app.category] or 49)
				all[#all + 1] = app
			end
		end
	end
	table.sort(all, function(a, b)
		if a.order ~= b.order then
			return a.order < b.order
		end
		return a.name:lower() < b.name:lower()
	end)
	return all
end

local kept_path = lumen.join(work, "catalogue.json")

local function read_kept()
	local data, signature = read(kept_path), read(kept_path .. ".sig")
	if data and signature then
		return parse_signed(data, signature)
	end
end

-- The newest catalogue there is: the server's, or the one kept when that can't be had, isn't signed, or is older (an old
-- one put back would bring back old, perhaps unsafe, versions). Then why too.
local function fetch_catalogue()
	local kept = read_kept()
	local url = source()
	local got, err = lumen.http(url, { max_bytes = MAX_CATALOGUE_BYTES })
	if not got or got.status ~= 200 then
		return kept, err or ("the server says " .. got.status)
	end
	local signature
	signature, err = lumen.http(url .. ".sig", { max_bytes = 4096 })
	if not signature or signature.status ~= 200 then
		return kept, err or "it has no signature"
	end
	local fresh
	fresh, err = parse_signed(got.body, signature.body)
	if not fresh then
		return kept, err
	end
	if kept and fresh.serial < kept.serial then
		return kept, "the server's is older than the one kept"
	end
	if not kept or fresh.serial > kept.serial then
		-- A cut between the two leaves a pair that doesn't match, which isn't used.
		write(kept_path, got.body)
		write(kept_path .. ".sig", signature.body)
	end
	lumen.log("catalogue", fresh.serial, "with", format.count(#fresh.apps, "app"))
	return fresh
end

-- What's installed

local function folder_of(app)
	return lumen.join(apps_dir, app.id)
end

-- The path in folder as this platform writes it.
local function in_folder(folder, path)
	return lumen.join(folder, (path:gsub("/", lumen.sep)))
end

local function receipt_of(app)
	local receipt = json.decode(read(lumen.join(folder_of(app), "app.json")) or "")
	if type(receipt) ~= "table" or type(receipt.files) ~= "table" then
		return nil
	end
	for _, file in ipairs(receipt.files) do
		if type(file) ~= "table" or not is_path(file.path) then
			return nil
		end
	end
	return receipt
end

-- Whether version a is after b, by their numbers in order: "0.10" is after "0.9", "1.2" after "1.1.5".
local function is_newer(a, b)
	local theirs = tostring(b):gmatch("%d+")
	for number in tostring(a):gmatch("%d+") do
		local mine, other = tonumber(number), tonumber(theirs() or 0)
		if mine ~= other then
			return mine > other
		end
	end
	return false
end

local function has_update(app, receipt)
	if receipt == nil then
		return false
	end
	-- The two lists number versions each in their own way, so from one to the other the versions' names are compared.
	if receipt.catalogue ~= app.catalogue then
		return is_newer(app.version, receipt.version)
	end
	return (tonumber(receipt.version_number) or 0) < app.version_number
end

-- Files and the folders above them, those that are left empty.
local function remove_files(folder, files)
	for _, file in ipairs(files) do
		os.remove(in_folder(folder, file.path))
	end
	for _, file in ipairs(files) do
		local parent = file.path:match("^(.*)/[^/]*$")
		while parent do
			os.remove(in_folder(folder, parent))
			parent = parent:match("^(.*)/[^/]*$")
		end
	end
end

-- The page

-- By its checksum, so a new one is fetched, and short, as FATX names are 42 characters at most.
local function shot_path(app)
	return lumen.join(work, "shots", app.screenshot_sha256:sub(1, 16) .. ".png")
end

local function has_shot(app)
	return is_hash(app.screenshot_sha256) and is_path(app.screenshot)
end

local function exists(path)
	local file = io.open(path, "rb")
	if file then
		file:close()
	end
	return file ~= nil
end

local open_app

local function show()
	if not page or not page:is_open() then
		return
	end
	local items = {}
	for _, app in ipairs(apps or {}) do
		local receipt = receipt_of(app)
		local detail = app.category_name .. " \u{B7} " .. format.size(app.package.size)
		if has_update(app, receipt) then
			detail = "update to " .. app.version
		elseif receipt then
			detail = "installed"
		elseif app.own then
			detail = detail .. " \u{B7} Lumen's list"
		end
		items[#items + 1] = { label = app.name, detail = detail,
			image = has_shot(app) and exists(shot_path(app)) and shot_path(app) or nil,
			action = function() open_app(app) end }
	end
	page:set_items(items)
end

-- The screenshots there aren't yet, one at a time, while the page is open; each is what the catalogue signed, or isn't
-- kept.
local function fetch_shots(mine)
	lumen.mkdir(lumen.join(work, "shots"))
	for _, app in ipairs(apps) do
		if page ~= mine or not mine:is_open() then
			return
		end
		if shots_base and not app.own and has_shot(app) and not exists(shot_path(app)) then
			local path = shot_path(app)
			local new = path .. ".new"
			local got, err = lumen.http(shots_base .. app.screenshot, { to = new, timeout_ms = 120000 })
			if got and got.status == 200 and lumen.sha256(new) == app.screenshot_sha256:lower() then
				os.rename(new, path)
				show()
			else
				os.remove(new)
				lumen.log("no screenshot of", app.id, err or got.status)
			end
		end
	end
end

-- Installing

-- A dialog kept at how far something is, its Cancel button stopping it: the function lumen.http and lumen.unzip call.
local function reporter(dialog, total)
	local shown
	return function(done, known)
		if not dialog:is_open() then
			return false
		end
		local all = known > 0 and known or total
		local status = format.size(done) .. " of " .. format.size(all)
		if status ~= shown then
			shown = status
			dialog:update({ progress = done / math.max(all, 1), status = status })
		end
	end
end

-- The app's package fetched to path and checked: true, or nil and why, with nothing left there.
local function download(app, path, dialog)
	local got, err = lumen.http(app.package.url, { to = path, timeout_ms = DOWNLOAD_MS,
		progress = reporter(dialog, app.package.size) })
	if not got then
		return nil, err
	elseif got.status ~= 200 then
		os.remove(path)
		if got.status == 404 or got.status == 410 then
			return nil, "It isn't at the address the list has any more: its author may have moved or replaced it."
		end
		return nil, "the server says " .. got.status
	end
	dialog:update({ text = "Checking the download...", progress = 0, status = "" })
	local digest
	digest, err = lumen.sha256(path, reporter(dialog, app.package.size))
	if digest ~= app.package.sha256:lower() then
		os.remove(path)
		return nil, digest and "the download isn't the package the catalogue lists: its checksum differs" or err
	end
	return true
end

-- One that's no zip or 7z: downloaded beside the apps' folders, so on their drive, and put in its own once it's checked. A
-- cancelled download's file goes a little after lumen.http returns, so the app's folder isn't made before; and the name
-- is short, as FATX's are and lumen.http adds to it.
local function install_bare(app, folder, dialog)
	local new = lumen.join(apps_dir, "lumen-download")
	local ok, err = download(app, new, dialog)
	if not ok then
		return nil, err
	end
	ok, err = lumen.mkdir(folder)
	if ok then
		local target = in_folder(folder, app.launch)
		-- FATX won't rename over a file.
		os.remove(target)
		ok, err = os.rename(new, target)
	end
	if not ok then
		os.remove(new)
		-- Only when nothing was in it.
		os.remove(folder)
		return nil, err
	end
	return true
end

-- A zip or a 7z: lumen.unzip sees which.
local function install_zip(app, folder, dialog)
	local zip = lumen.join(work, app.id .. ".zip")
	local ok, err = download(app, zip, dialog)
	if not ok then
		return nil, err
	end
	dialog:update({ text = "Installing in " .. folder, progress = 0, status = "" })
	local total = 0
	for _, file in ipairs(app.files) do
		total = total + file.size
	end
	ok, err = lumen.unzip(zip, folder, app.files, reporter(dialog, total))
	os.remove(zip)
	return ok, err
end

local function install(app, dialog)
	local folder = folder_of(app)
	-- Lumen's own folder may be beside the apps': nothing is unpacked over it.
	if folder:lower() == lumen.base:lower():gsub("[/\\]+$", "") then
		return nil, "Lumen itself is in " .. folder
	end
	local ok, err = lumen.mkdir(apps_dir)
	if not ok then
		return nil, err
	end
	local before = receipt_of(app)
	ok, err = (app.package.bare and install_bare or install_zip)(app, folder, dialog)
	if not ok then
		return nil, err
	end
	-- What the version before had and this one hasn't.
	if before then
		local now, gone = {}, {}
		for _, file in ipairs(app.files) do
			now[file.path:lower()] = true
		end
		for _, file in ipairs(before.files) do
			if not now[file.path:lower()] then
				gone[#gone + 1] = file
			end
		end
		remove_files(folder, gone)
	end
	local files = {}
	for i, file in ipairs(app.files) do
		files[i] = { path = file.path, size = file.size, sha256 = file.sha256 }
	end
	local receipt
	receipt, err = json.encode({ id = app.id, name = app.name, author = app.author, version = app.version,
		version_number = app.version_number, title_id = app.title_id, catalogue = app.catalogue,
		serial = app.serial, files = files })
	if receipt then
		ok, err = write(lumen.join(folder, "app.json"), receipt)
	end
	if not receipt or not ok then
		-- Without one it couldn't be removed from here. An app that was there before still has its old one.
		if not before then
			remove_files(folder, app.files)
			os.remove(folder)
		end
		return nil, err
	end
	return true
end

local function say(title, text)
	local dialog = lumen.dialog({ title = title, text = text })
	if dialog then
		dialog:wait()
	end
end

-- The library looked at again, and whether the app is in it.
local function in_library(app)
	lumen.rescan()
	local folder = folder_of(app):lower()
	for _, game in ipairs(lumen.games()) do
		if game.dir and game.dir:lower() == folder then
			return true
		end
	end
	return false
end

local function start(app)
	local ok, err = lumen.launch(in_folder(folder_of(app), app.launch))
	if not ok then
		say(app.name, "It didn't start: " .. tostring(err))
	end
end

local function run_install(app, updating)
	if (app.own or app.author ~= MAINTAINER) and not updating then
		local text = app.name .. " is by " .. app.author .. ", not by " ..
			(app.own and "Lumen, whose list it's on" or MAINTAINER .. ", who keep the catalogue") .. ". It's checked to be " ..
			"the file that was listed, but like any homebrew it has the whole console to itself once it starts."
		if app.own and is_text(app.needs) then
			text = text .. "\n\nTo run, it needs: " .. app.needs
		end
		local dialog = lumen.dialog({ title = "Install " .. app.name .. "?", buttons = { "Cancel", "Install" }, text = text })
		if not dialog or dialog:wait() ~= 2 then
			return
		end
	end
	local dialog = lumen.dialog({ title = (updating and "Updating " or "Installing ") .. app.name,
		text = "Downloading version " .. app.version, progress = 0, buttons = { "Cancel" } })
	if not dialog then
		return
	end
	local ok, err = install(app, dialog)
	dialog:close()
	lumen.log(app.id, app.version, ok and "installed" or "not installed", err)
	show()
	if not ok then
		if err ~= "cancelled" then
			say("Can't install " .. app.name, tostring(err))
		end
		return
	end
	local text = "Version " .. app.version .. " is in " .. folder_of(app) .. "."
	if not in_library(app) then
		text = text .. "\nIt isn't among your games, as " .. apps_dir .. " isn't one of the game folders: add it in " ..
			"Menu > Games > Game folders, or start it from here."
	end
	if is_text(app.needs) then
		text = text .. "\n\nTo run, it needs: " .. app.needs
	end
	local done = lumen.dialog({ title = app.name .. (updating and " is updated" or " is installed"), text = text,
		buttons = { "Close", "Start" } })
	if done and done:wait() == 2 then
		start(app)
	end
end

local function remove(app, receipt)
	local folder = folder_of(app)
	local dialog = lumen.dialog({ title = "Remove " .. app.name .. "?", buttons = { "Cancel", "Remove" },
		text = "The " .. format.count(#receipt.files, "file") .. " that came with it are deleted from " .. folder ..
			".\nWhat you or the app added there, such as games and saves, stays." })
	if not dialog or dialog:wait() ~= 2 then
		return
	end
	remove_files(folder, receipt.files)
	local ok, err = os.remove(lumen.join(folder, "app.json"))
	-- Only when nothing is left in it.
	local empty = os.remove(folder)
	lumen.log(app.id, ok and "removed" or "not removed", err)
	show()
	lumen.rescan()
	if ok then
		lumen.notify(app.name .. " removed" .. (empty and "" or "; your files are still in " .. folder))
	else
		say("Can't remove " .. app.name, tostring(err))
	end
end

local function app_dialog(app)
	local receipt = receipt_of(app)
	local update = has_update(app, receipt)
	local lines = is_text(app.sentence) and { app.sentence, "" } or {}
	if is_text(app.needs) then
		lines[#lines + 1] = "Needs: " .. app.needs
	end
	lines[#lines + 1] = "By " .. app.author .. (is_text(app.license) and " \u{B7} " .. app.license or "")
	lines[#lines + 1] = "Version " .. app.version .. " \u{B7} " .. format.size(app.package.size) .. " to download, from " ..
		(app.own and "Lumen's list" or "the online catalogue")
	if receipt then
		lines[#lines + 1] = update and "Installed: " .. tostring(receipt.version) or "Installed"
	end
	if (update or not receipt) and is_text(app.changes) then
		lines[#lines + 1] = "New: " .. app.changes
	end
	-- What's likeliest is on the right, and selected (docs/HIG.md).
	local buttons = not receipt and { "Close", "Install" } or update and { "Close", "Remove", "Start", "Update" } or
		{ "Close", "Remove", "Start" }
	local dialog = lumen.dialog({ title = app.name, text = table.concat(lines, "\n"), buttons = buttons, selected = #buttons,
		image = has_shot(app) and exists(shot_path(app)) and shot_path(app) or nil })
	if not dialog then
		return
	end
	local _, choice = dialog:wait()
	if choice == "Install" or choice == "Update" then
		run_install(app, choice == "Update")
	elseif choice == "Start" then
		start(app)
	elseif choice == "Remove" then
		remove(app, receipt)
	end
end

open_app = function(app)
	if busy then
		return
	end
	busy = true
	lumen.spawn(function()
		-- One that fails mustn't leave the page unable to open another.
		local ok, err = xpcall(app_dialog, debug.traceback, app)
		busy = false
		if not ok then
			error(err, 0)
		end
	end)
end

lumen.menu("Get homebrew", function()
	page = lumen.page({ title = "Get homebrew", empty = "Fetching the catalogue..." })
	local mine = page
	lumen.spawn(function()
		lumen.mkdir(work)
		local list, err = fetch_catalogue()
		if err then
			lumen.log("catalogue:", err)
		end
		if page ~= mine or not page:is_open() then
			return
		end
		local own = read_own()
		if not list and not own then
			page:set_empty("Can't get the catalogue: " .. tostring(err))
			return
		end
		if err then
			lumen.notify((list and "Showing the catalogue from last time: " or "Showing only Lumen's own list, no catalogue: ") ..
				err)
		end
		apps, shots_base = merge(list, own), list and list.url:match("^(.*/)")
		show()
		-- One task at a time: the page closed and opened again waits for the picture its last task was at.
		while fetching do
			lumen.sleep(50)
		end
		if page == mine and mine:is_open() then
			fetching = true
			local ok, why = xpcall(fetch_shots, debug.traceback, mine)
			fetching = false
			if not ok then
				error(why, 0)
			end
		end
	end)
end, { area = "games" })
