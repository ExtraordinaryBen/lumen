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
		lumen.sleep(0)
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

function lumen.every(ms, fn)
	return lumen.spawn(function()
		while true do
			lumen.sleep(ms)
			fn()
		end
	end)
end

function lumen.after(ms, fn)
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
end

-- Pages: lists on the dashboard's stack. Items are { label = , detail = , action = function(item, page) }, or strings.

local pages = {}
local Page = {}
Page.__index = Page

local function rows_of(items)
	local rows = {}
	for i, item in ipairs(items or {}) do
		if type(item) == "table" then
			rows[i] = { tostring(item.label or ""), tostring(item.detail or ""), item.action ~= nil }
		else
			rows[i] = { tostring(item), "", false }
		end
	end
	return rows
end

function lumen.page(def)
	def = def or {}
	local page = setmetatable({ plugin = current, items = def.items or {}, on_back = def.on_back }, Page)
	page.id = C.page_push(tostring(def.title or ""), rows_of(page.items), def.empty and tostring(def.empty) or nil)
	if page.id then
		pages[page.id] = page
	end
	return page
end

function Page:set_items(items)
	self.items = items or {}
	C.page_set(self.id, nil, rows_of(self.items))
end

function Page:set_title(title)
	C.page_set(self.id, tostring(title), nil)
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

-- The menu: entries plugins add to the Settings page, above Lumen's own.

local menu = {}

function lumen.menu(label, fn)
	assert(type(fn) == "function", "lumen.menu needs a label and a function")
	menu[#menu + 1] = { label = tostring(label), fn = fn, plugin = current }
	C.menu_changed()
end

function lumen._menu()
	local labels = {}
	for i, entry in ipairs(menu) do
		labels[i] = entry.label
	end
	return labels
end

function lumen._menu_select(index)
	local entry = menu[index]
	if entry then
		call(entry.plugin, entry.fn)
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
