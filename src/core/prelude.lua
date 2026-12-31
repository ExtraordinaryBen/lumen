-- The Lua half of Lumen's plugin API, run once in the plugins' state before any plugin. lm_lua.c passes the C
-- primitives in as C and sets the table this returns as the global lumen. docs/PLUGINS.md is the reference.
local C = ...

local lumen = {
	version = C.version,
	platform = C.platform,
	sep = C.sep,
	base = C.base,
	now = C.now,
	address = C.address,
	games = C.games,
	tags = C.tags,
	exif = C.exif,
	network = C.network,
	title = C.title,
	set_title = C.set_title,
	list = C.list,
	mkdir = C.mkdir,
	rescan = C.rescan,
	gameshare = C.gameshare,
	setting = C.setting,
	disc = C.disc,
	set_disc_info = C.set_disc_info,
	art_changed = C.art_changed,
	clock = C.clock,
	set_time_zone = C.set_time_zone,
	console = C.console,
	set_tray = C.set_tray,
	power = C.power,
}

-- The plugin whose code is running, so a callback's errors are put down to the plugin that registered it.
local current = nil
-- Each plugin's folder, by its name, for lumen.native.
local plugin_dirs = {}

local function report(plugin, err)
	C.error(plugin or "?", tostring(err))
end

-- Runs fn(...) as plugin's code; errors are reported, not raised. Returns fn's success and its first result.
local function call(plugin, fn, ...)
	local previous = current
	current = plugin
	local ok, result = xpcall(fn, debug.traceback, ...)
	current = previous
	if not ok then
		report(plugin, result)
	end
	return ok, result
end

local function text_of(...)
	local parts = {}
	for i = 1, select("#", ...) do
		parts[i] = tostring((select(i, ...)))
	end
	return table.concat(parts, " ")
end

function lumen.log(...)
	C.log((current and ("[" .. current .. "] ") or "") .. text_of(...))
end

function lumen.notify(...)
	C.notify(text_of(...))
end

function lumen.launch(path)
	return C.launch(path)
end

function lumen.join(...)
	local parts = { ... }
	local out = parts[1] or ""
	for i = 2, #parts do
		local last = out:sub(-1)
		if out == "" or last == lumen.sep or last == ":" then
			out = out .. parts[i]
		else
			out = out .. lumen.sep .. parts[i]
		end
	end
	return out
end

-- Saved values: each plugin's own, kept in lumen.db as JSON text, so they last across starts. Writing waits for the
-- disk, so a plugin saves when something changes, not every frame.

local function the_plugin(what)
	if not current then
		error(what .. " works only in a plugin's code", 3)
	end
	return current
end

local function json()
	return require("json")
end

local function check_key(key, what)
	if type(key) ~= "string" or key == "" then
		error(what .. " needs a key, a string", 3)
	end
end

lumen.store = {}

-- The value saved under key, or default when there's none.
function lumen.store.get(key, default)
	check_key(key, "lumen.store.get")
	local text = C.store_get(the_plugin("lumen.store.get"), key)
	if text == nil then
		return default
	end
	local value = json().decode(text)
	if value == nil then
		return default
	end
	return value
end

-- Saves value (a string, number, boolean, or a table of them) under key; nil removes it. True, or nil and why.
function lumen.store.set(key, value)
	check_key(key, "lumen.store.set")
	local plugin = the_plugin("lumen.store.set")
	if value == nil then
		return C.store_set(plugin, key, nil)
	end
	local text, err = json().encode(value)
	if not text then
		return nil, err
	end
	return C.store_set(plugin, key, text)
end

function lumen.store.remove(key)
	return lumen.store.set(key, nil)
end

-- The keys the plugin has saved, sorted.
function lumen.store.keys()
	return C.store_keys(the_plugin("lumen.store.keys"))
end

-- What the Plugins page says of the plugin: { description =, version =, author = }, each optional.
function lumen.about(info)
	if type(info) ~= "table" then
		error("lumen.about needs a table: { description =, version =, author = }", 2)
	end
	local plugin = the_plugin("lumen.about")
	local function text(value)
		return value ~= nil and tostring(value) or nil
	end
	C.about(plugin, text(info.description), text(info.version), text(info.author))
end

-- Tasks: coroutines the dashboard resumes each frame once they're due, so a plugin can wait without stopping it.

local tasks = {}
-- The task being resumed, for calls that wait on its behalf.
local running_task = nil
local Task = {}
Task.__index = Task

function Task:cancel()
	self.cancelled = true
end

function Task:running()
	return not self.cancelled and coroutine.status(self.co) ~= "dead"
end

function lumen.spawn(fn, ...)
	assert(type(fn) == "function", "lumen.spawn needs a function")
	local task = setmetatable({ co = coroutine.create(fn), plugin = current, wake = 0, args = table.pack(...) }, Task)
	tasks[#tasks + 1] = task
	return task
end

-- Waits ms milliseconds (0: until the next frame) inside a task.
function lumen.sleep(ms)
	local _, main = coroutine.running()
	if main then
		error("lumen.sleep works only inside lumen.spawn", 2)
	end
	coroutine.yield(C.now() + (ms or 0))
end

-- Waits until the socket can be read (or written, when writing is true), or timeout_ms passes; true when ready. For
-- LuaSocket sockets inside a task.
function lumen.wait_socket(sock, writing, timeout_ms)
	local socket = require("socket")
	local deadline = timeout_ms and (C.now() + timeout_ms)
	while true do
		local readable, writable = socket.select(writing and {} or { sock }, writing and { sock } or {}, 0)
		if (writing and #writable > 0) or (not writing and #readable > 0) then
			return true
		end
		if deadline and C.now() >= deadline then
			return false
		end
		lumen.sleep(0)
	end
end

-- HTTP and HTTPS: requests running in Lumen's C side (lm_http.c), waited for inside a task. Those whose task has
-- ended are cancelled at the next tick.

local http_waiting = {}
local resolve_waiting = {}
-- Package jobs and dialogs, by the task they're for.
local job_waiting = {}
local dialogs = {}

function lumen.http(url, options)
	local _, main = coroutine.running()
	if main or not running_task then
		error("lumen.http works only inside lumen.spawn", 2)
	end
	assert(type(url) == "string", "lumen.http needs a URL")
	local id, err = C.http_start(url, options or {})
	if not id then
		return nil, err
	end
	http_waiting[id] = running_task
	while true do
		local done, response, why = C.http_result(id)
		if done then
			http_waiting[id] = nil
			return response, why
		end
		if options and options.progress and options.progress(C.http_progress(id)) == false then
			http_waiting[id] = nil
			C.http_cancel(id)
			return nil, "cancelled"
		end
		lumen.sleep(0)
	end
end

-- Packages: a signature or checksum checked and a zip unpacked, on a thread of Lumen's own (lm_package.c), waited for
-- inside a task.

local function in_task(what)
	local _, main = coroutine.running()
	if main or not running_task then
		error(what .. " works only inside lumen.spawn", 3)
	end
end

-- Waits for job; progress(done, total) is called each frame, and returning false asks it to stop.
local function wait_job(job, err, progress)
	if not job then
		return nil, err
	end
	job_waiting[job] = running_task
	while true do
		local done, result, why = C.job_result(job)
		if done then
			job_waiting[job] = nil
			C.job_free(job)
			return result, why
		end
		if progress and progress(C.job_progress(job)) == false then
			C.job_cancel(job)
		end
		lumen.sleep(0)
	end
end

-- Whether signature (DER, ECDSA with SHA-256) is data's under key, a PEM public key: true, or nil and why.
function lumen.verify(data, signature, key)
	in_task("lumen.verify")
	return wait_job(C.job_verify(data, signature, key))
end

-- A file's SHA-256 as hex, or nil and why.
function lumen.sha256(path, progress)
	in_task("lumen.sha256")
	local job, err = C.job_sha256(path)
	return wait_job(job, err, progress)
end

-- Unpacks files, a list of { path =, size =, sha256 = }, from a zip or 7z into folder: all of them, or none. True, or nil and
-- why.
function lumen.unzip(zip, folder, files, progress)
	in_task("lumen.unzip")
	local job, err = C.job_unzip(zip, folder, files)
	return wait_job(job, err, progress)
end

-- The dialog: a box over the page, with buttons. It belongs to the task that opened it, and goes when that ends.

local Dialog = {}
Dialog.__index = Dialog

local dialog_fields

function lumen.dialog(def)
	in_task("lumen.dialog")
	if type(def) ~= "table" then
		error("lumen.dialog needs a table: { title =, text =, image =, progress =, status =, buttons = { \"OK\" }, selected = }", 2)
	end
	local fields = dialog_fields(def)
	local id = C.dialog_open()
	if not id then
		return nil, "another dialog is open"
	end
	local dialog = setmetatable({ id = id, plugin = current, buttons = def.buttons or { "OK" } }, Dialog)
	C.dialog_set(id, fields)
	dialogs[id] = { dialog = dialog, task = running_task }
	return dialog
end

-- Changes what's given, as lumen.dialog takes it; image = false and progress = false take those away.
function Dialog:update(def)
	local fields = dialog_fields(def)
	self.buttons = def.buttons or self.buttons
	C.dialog_set(self.id, fields)
end

function Dialog:is_open()
	return dialogs[self.id] ~= nil
end

function Dialog:close()
	dialogs[self.id] = nil
	C.dialog_close(self.id)
end

-- The button pressed, its place and its label; nil while it's open, and when it was closed with B.
function Dialog:answer()
	if self.pressed then
		return self.pressed, self.buttons[self.pressed]
	end
end

-- Waits until it's answered or closed: the answer.
function Dialog:wait()
	in_task("dialog:wait")
	while self:is_open() do
		lumen.sleep(0)
	end
	return self:answer()
end

function lumen._dialog(id, answer)
	local entry = dialogs[id]
	dialogs[id] = nil
	if entry and answer > 0 then
		entry.dialog.pressed = answer
	end
end

-- Name lookups, each on a thread of Lumen's own (lm_resolve.c), waited for inside a task: LuaSocket's block.

local RESOLVE_TIMEOUT_MS = 10000

function lumen.resolve(name, timeout_ms)
	local _, main = coroutine.running()
	if main or not running_task then
		error("lumen.resolve works only inside lumen.spawn", 2)
	end
	assert(type(name) == "string", "lumen.resolve needs a name")
	local id, err = C.resolve_start(name)
	if not id then
		return nil, err
	end
	resolve_waiting[id] = running_task
	local deadline = C.now() + (timeout_ms or RESOLVE_TIMEOUT_MS)
	while true do
		local done, address, why = C.resolve_result(id)
		if done then
			resolve_waiting[id] = nil
			return address, why
		end
		if C.now() >= deadline then
			C.resolve_cancel(id)
			resolve_waiting[id] = nil
			return nil, "timed out"
		end
		lumen.sleep(0)
	end
end

-- A line of text from the player: the on-screen keyboard on the console, waited for inside a task. One question at a
-- time, across all plugins.
function lumen.ask(title, initial, max_bytes)
	local _, main = coroutine.running()
	if main or not running_task then
		error("lumen.ask works only inside lumen.spawn", 2)
	end
	if type(title) ~= "string" then
		error("lumen.ask needs a title, the question shown over the keyboard", 2)
	end
	local ok, err = C.ask_start(title, initial ~= nil and tostring(initial) or "", max_bytes)
	if not ok then
		return nil, err
	end
	while true do
		local done, text = C.ask_result()
		if done then
			return text
		end
		lumen.sleep(0)
	end
end

-- Native plugins (include/lumen_native.h): name is a file in the plugin's own folder, without its ending, which is the
-- platform's (".so" on a PC, ".xex" on the console); a path with a separator is taken as it is.

function lumen.native(name)
	assert(type(name) == "string" and name ~= "", "lumen.native needs a file's name")
	local path = name
	if not name:find(lumen.sep, 1, true) and not name:find(":", 1, true) then
		local dir = current and plugin_dirs[current]
		if not dir then
			return nil, "lumen.native: no plugin folder to look in"
		end
		path = lumen.join(dir, name .. C.native_suffix)
	end
	return C.native_load(path)
end

local function check_timer(what, ms, fn)
	if type(ms) ~= "number" or ms < 0 then
		error(what .. " needs a time in milliseconds, then a function", 3)
	end
	if type(fn) ~= "function" then
		error(what .. " needs a function after the time", 3)
	end
end

function lumen.every(ms, fn)
	check_timer("lumen.every", ms, fn)
	return lumen.spawn(function()
		while true do
			lumen.sleep(ms)
			fn()
		end
	end)
end

function lumen.after(ms, fn)
	check_timer("lumen.after", ms, fn)
	return lumen.spawn(function()
		lumen.sleep(ms)
		fn()
	end)
end

local function resume(task, now)
	local previous, previous_task = current, running_task
	current, running_task = task.plugin, task
	local ok, wake
	if task.args then
		local args = task.args
		task.args = nil
		ok, wake = coroutine.resume(task.co, table.unpack(args, 1, args.n))
	else
		ok, wake = coroutine.resume(task.co)
	end
	current, running_task = previous, previous_task
	if not ok then
		report(task.plugin, debug.traceback(task.co, wake))
		task.cancelled = true
	elseif coroutine.status(task.co) ~= "dead" then
		task.wake = type(wake) == "number" and wake or now
	end
end

function lumen._tick()
	local now = C.now()
	-- Tasks spawned during this tick wait for the next.
	local count = #tasks
	for i = 1, count do
		local task = tasks[i]
		if not task.cancelled and task.wake <= now and coroutine.status(task.co) ~= "dead" then
			resume(task, now)
		end
	end
	local kept = {}
	for _, task in ipairs(tasks) do
		if not task.cancelled and coroutine.status(task.co) ~= "dead" then
			kept[#kept + 1] = task
		end
	end
	tasks = kept
	for id, task in pairs(http_waiting) do
		if not task:running() then
			C.http_cancel(id)
			http_waiting[id] = nil
		end
	end
	for id, task in pairs(resolve_waiting) do
		if not task:running() then
			C.resolve_cancel(id)
			resolve_waiting[id] = nil
		end
	end
	for job, task in pairs(job_waiting) do
		if not task:running() then
			-- Freed once it has stopped, as freeing it before would wait for that.
			C.job_cancel(job)
			if C.job_result(job) then
				C.job_free(job)
				job_waiting[job] = nil
			end
		end
	end
	for _, entry in pairs(dialogs) do
		if not entry.task:running() then
			entry.dialog:close()
		end
	end
end

-- Pages: lists on the dashboard's stack. Items are { label = , detail = , action = function(item, page) }, or strings.

local pages = {}
local Page = {}
Page.__index = Page

-- An image's path as Lumen opens it: one relative to the plugin's folder joined to it; nil for none.
local function image_path(plugin, path)
	if path == nil or path == "" then
		return nil
	end
	path = tostring(path)
	if path:sub(1, 1) == "/" or path:find(":", 1, true) then
		return path
	end
	local dir = plugin and plugin_dirs[plugin]
	return dir and lumen.join(dir, path) or path
end

-- A dialog's fields as lm_lua.c takes them.
dialog_fields = function(def)
	local fields = { progress = def.progress, selected = def.selected }
	for _, key in ipairs({ "title", "text", "status" }) do
		fields[key] = def[key] ~= nil and tostring(def[key]) or nil
	end
	if def.image ~= nil then
		fields.image = def.image and image_path(current, def.image) or false
	end
	if def.buttons ~= nil then
		if type(def.buttons) ~= "table" or #def.buttons < 1 or #def.buttons > 4 then
			error("a dialog's buttons are a list of one to four labels", 3)
		end
		fields.buttons = {}
		for i, label in ipairs(def.buttons) do
			fields.buttons[i] = tostring(label)
		end
	end
	return fields
end

local function rows_of(items, what, plugin)
	if items ~= nil and type(items) ~= "table" then
		error(what .. " needs items as a list: { \"Text\", { label =, detail =, image =, action = function(item, page) end } }", 3)
	end
	local rows = {}
	for i, item in ipairs(items or {}) do
		if type(item) == "table" then
			rows[i] = { tostring(item.label or ""), tostring(item.detail or ""), item.action ~= nil,
				image_path(plugin, item.image) }
		else
			rows[i] = { tostring(item), "", false }
		end
	end
	return rows
end

function lumen.page(def)
	if def ~= nil and type(def) ~= "table" then
		error("lumen.page needs a table: { title =, items =, empty =, image =, on_back = }", 2)
	end
	def = def or {}
	if def.on_back ~= nil and type(def.on_back) ~= "function" then
		error("lumen.page's on_back is a function(page), returning true to keep the page open", 2)
	end
	local page = setmetatable({ plugin = current, items = def.items or {}, on_back = def.on_back }, Page)
	page.id = C.page_push(tostring(def.title or ""), rows_of(page.items, "lumen.page", current),
		def.empty and tostring(def.empty) or nil, image_path(current, def.image))
	if page.id then
		pages[page.id] = page
	end
	return page
end

function Page:set_items(items)
	local rows = rows_of(items, "page:set_items", self.plugin)
	self.items = items or {}
	C.page_set(self.id, nil, rows)
end

-- What the page says while it has no items.
function Page:set_empty(text)
	C.page_set(self.id, nil, nil, tostring(text or ""))
end

function Page:set_title(title)
	C.page_set(self.id, tostring(title), nil)
end

-- The picture beside the list when the selected item has no image of its own: a file, in the plugin's folder unless
-- the path says otherwise; nil for none.
function Page:set_image(path)
	C.page_picture(self.id, image_path(self.plugin, path))
end

function Page:selected()
	local index = C.page_selected(self.id)
	return index and self.items[index], index
end

function Page:close()
	C.page_close(self.id)
end

function Page:is_open()
	return pages[self.id] == self
end

function lumen._select(id, index)
	local page = pages[id]
	local item = page and page.items[index]
	if type(item) == "table" and item.action then
		call(page.plugin, item.action, item, page)
	end
end

function lumen._back(id)
	local page = pages[id]
	if page and page.on_back then
		local ok, handled = call(page.plugin, page.on_back, page)
		return ok and handled == true
	end
	return false
end

function lumen._closed(id)
	pages[id] = nil
end

-- Events: what plugins listen for with lumen.on, which Lumen sends with lumen._event.

local listeners = {}

function lumen.on(name, fn)
	assert(type(name) == "string" and type(fn) == "function", "lumen.on needs an event's name and a function")
	listeners[name] = listeners[name] or {}
	table.insert(listeners[name], { fn = fn, plugin = current })
end

function lumen._event(name)
	for _, listener in ipairs(listeners[name] or {}) do
		call(listener.plugin, listener.fn)
	end
end

-- Sets the console's clock, in seconds since 1970, UTC. Plugins listening for "clock" are told, as HTTPS needs it right.
function lumen.set_time(seconds)
	local ok, err = C.set_time(seconds)
	if ok then
		lumen._event("clock")
	end
	return ok, err
end

-- The menu: entries plugins add to the Menu's areas (Start on the games), Plugins unless they say another.

local menu = {}
local AREAS = { plugins = true, games = true, music = true, gameshare = true, system = true }

function lumen.menu(label, fn, options)
	if type(fn) ~= "function" or (options ~= nil and type(options) ~= "table") then
		error("lumen.menu needs a label, then the function to run when it's chosen, then optionally { area = } " ..
			"(\"plugins\", \"games\", \"music\", \"gameshare\" or \"system\")", 2)
	end
	local area = options and options.area or "plugins"
	if not AREAS[area] then
		error("lumen.menu's area is \"plugins\", \"games\", \"music\", \"gameshare\" or \"system\", not " ..
			tostring(area), 2)
	end
	menu[#menu + 1] = { label = tostring(label), fn = fn, plugin = current, area = area }
	C.menu_changed()
end

function lumen._menu()
	local entries = {}
	for i, entry in ipairs(menu) do
		entries[i] = { entry.label, entry.area }
	end
	return entries
end

function lumen._menu_select(index)
	local entry = menu[index]
	if entry then
		call(entry.plugin, entry.fn)
	end
end

-- Games' actions: what plugins offer on a game's page, which Y on a game opens.

local game_actions = {}

function lumen.game_action(label, fn, when)
	if type(fn) ~= "function" or (when ~= nil and type(when) ~= "function") then
		error("lumen.game_action needs a label, the function(game) to run when it's chosen, and, if not every game " ..
			"has it, a function(game) saying whether one does (true, or the text to show beside it)", 2)
	end
	game_actions[#game_actions + 1] = { label = tostring(label), fn = fn, when = when, plugin = the_plugin("lumen.game_action") }
end

function lumen._game_actions(game)
	local list = {}
	for i, action in ipairs(game_actions) do
		local shown, detail = true, nil
		if action.when then
			local ok, result = call(action.plugin, action.when, game)
			shown = ok and result ~= nil and result ~= false
			detail = type(result) == "string" and result or nil
		end
		if shown then
			list[#list + 1] = { i, action.label, detail or "" }
		end
	end
	return list
end

function lumen._game_action(index, game)
	local action = game_actions[index]
	if action then
		call(action.plugin, action.fn, game)
	end
end

-- Settings: what a plugin lets the player choose, on a page Lumen makes for it (Settings > Plugins > the plugin >
-- Settings, or lumen.open_settings()), kept with lumen.store under each setting's key.

local plugin_settings = {}

local function setting_kind(def)
	if def.choices ~= nil then
		return "choice"
	elseif type(def.default) == "boolean" then
		return "switch"
	elseif def.default == nil or type(def.default) == "string" then
		return "text"
	end
end

local function setting_default(def)
	if def.choices ~= nil and def.default == nil then
		return def.choices[1]
	end
	return def.default
end

-- A setting's value, or its default when none is saved or the one saved isn't one of its choices any more.
local function setting_value(def)
	local value = lumen.store.get(def.key)
	if value == nil then
		return setting_default(def)
	end
	if def.choices ~= nil then
		for _, choice in ipairs(def.choices) do
			if choice == value then
				return value
			end
		end
		return setting_default(def)
	end
	return value
end

local function setting_text(def, value)
	if setting_kind(def) == "switch" then
		return value and "On" or "Off"
	elseif value == nil or value == "" then
		return "not set"
	end
	return tostring(value)
end

function lumen.settings(defs, on_change)
	local usage = "lumen.settings needs a list of settings, each { key =, label =, and choices = { ... }, a default " ..
		"of true or false for a switch, or a default text (max = its length) for one typed }, then optionally a " ..
		"function(key, value) run when one changes"
	if type(defs) ~= "table" or (on_change ~= nil and type(on_change) ~= "function") then
		error(usage, 2)
	end
	local plugin = the_plugin("lumen.settings")
	local by_key = {}
	for i, def in ipairs(defs) do
		if type(def) ~= "table" or type(def.key) ~= "string" or def.key == "" or setting_kind(def) == nil or
			(def.choices ~= nil and (type(def.choices) ~= "table" or #def.choices == 0)) then
			error(usage .. " (setting " .. i .. " isn't)", 2)
		end
		by_key[def.key] = def
	end
	plugin_settings[plugin] = { defs = defs, on_change = on_change }
	-- Each setting's value read as values.<key>, and set as values.<key> = value, which saves it.
	return setmetatable({}, {
		__index = function(_, key)
			local def = by_key[key]
			return def and setting_value(def)
		end,
		__newindex = function(_, key, value)
			if not by_key[key] then
				error("no setting " .. tostring(key), 2)
			end
			lumen.store.set(key, value)
		end,
	})
end

local function settings_items(plugin, page)
	local entry = plugin_settings[plugin]
	local items = {}
	local function changed(def, value)
		lumen.store.set(def.key, value)
		page:set_items(settings_items(plugin, page))
		if entry.on_change then
			entry.on_change(def.key, value)
		end
	end
	for _, def in ipairs(entry.defs) do
		local kind, value = setting_kind(def), setting_value(def)
		local label = tostring(def.label or def.key)
		items[#items + 1] = { label = label, detail = setting_text(def, value), action = function()
			if kind == "switch" then
				changed(def, not value)
			elseif kind == "choice" then
				local at = 1
				for i, choice in ipairs(def.choices) do
					if choice == value then
						at = i
					end
				end
				changed(def, def.choices[at % #def.choices + 1])
			else
				lumen.spawn(function()
					local text = lumen.ask(label, value or "", def.max or 256)
					if text ~= nil and page:is_open() then
						changed(def, text)
					end
				end)
			end
		end }
	end
	return items
end

-- The plugin's settings page.
function lumen.open_settings()
	local plugin = the_plugin("lumen.open_settings")
	if not plugin_settings[plugin] then
		error("lumen.open_settings needs lumen.settings first", 2)
	end
	local page = lumen.page({ title = "Settings" })
	page:set_items(settings_items(plugin, page))
	return page
end

function lumen._has_settings(plugin)
	return plugin_settings[plugin] ~= nil
end

function lumen._open_settings(plugin)
	if plugin_settings[plugin] then
		call(plugin, lumen.open_settings)
	end
end

-- Plugins: each runs in its own environment, which reads through to the shared globals, so one plugin's globals don't
-- clash with another's.

function lumen._load(name, dir, main)
	plugin_dirs[name] = dir
	local env = setmetatable({ PLUGIN = { name = name, dir = dir } }, { __index = _G })
	local file, err = io.open(main, "rb")
	if not file then
		return false, err
	end
	local code = file:read("a")
	file:close()
	-- Named main.lua, not its full path, so errors stay short enough to read on screen.
	local chunk
	chunk, err = load(code, "@main.lua", "t", env)
	if not chunk then
		return false, err
	end
	return call(name, chunk)
end

return lumen
