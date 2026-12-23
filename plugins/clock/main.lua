-- clock: the console's clock and time zone, in Menu > System > Clock: the time from an internet time server (NTP), at
-- start or when asked, or typed; the time zone from a list; summer time on or off. The system keeps them, so other
-- dashboards and games have them too. NTP isn't encrypted, so it works while the clock is too wrong for HTTPS.
--
-- Where the console's clock can't be set (lumen.clock().can_set), the page only shows it.

-- Asked in turn until one answers.
local SERVERS = { "time.cloudflare.com", "time.google.com" }
local PORT = 123
local ANSWER_MS = 3000
-- How long the network is waited for after Lumen starts.
local NETWORK_MS = 60000
-- A clock this close is left as it is: an answer is that late or early itself, and the clock shows minutes.
local CLOSE_S = 2
-- 1970 in NTP's seconds, which count from 1900 and start over in 2036.
local NTP_EPOCH = 2208988800
local NTP_ERA = 1 << 32
-- Nothing earlier than this version of Lumen can be right.
local EARLIEST = 1782864000 -- 2026-07-01

local chunk = assert(loadfile(lumen.join(PLUGIN.dir, "zones.lua")))
local zones = chunk()

local settings = lumen.settings({
	{ key = "at_start", label = "Set the clock when Lumen starts", default = true },
	{ key = "server", label = "Time server", default = "", max = 80 },
})

local page
local syncing = false
-- What the last sync came to, for its row.
local last = "not asked yet"

local DAYS = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" }
local MONTHS = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
	"November", "December" }

-- Days since 1970 of a date, and the date of a time, both without the system's time zone (os.date and os.time have their
-- own idea of it, from when Lumen started).
local function days_of(year, month, day)
	if month <= 2 then
		year = year - 1
	end
	local era = year // 400
	local yoe = year - era * 400
	local doy = (153 * (month + (month > 2 and -3 or 9)) + 2) // 5 + day - 1
	return era * 146097 + yoe * 365 + yoe // 4 - yoe // 100 + doy - 719468
end

local function date_of(time)
	time = math.floor(time)
	local days, rest = time // 86400, time % 86400
	local z = days + 719468
	local era = z // 146097
	local doe = z - era * 146097
	local yoe = (doe - doe // 1460 + doe // 36524 - doe // 146096) // 365
	local doy = doe - (365 * yoe + yoe // 4 - yoe // 100)
	local mp = (5 * doy + 2) // 153
	local month = mp < 10 and mp + 3 or mp - 9
	return {
		year = yoe + era * 400 + (month <= 2 and 1 or 0), month = month, day = doy - (153 * mp + 2) // 5 + 1,
		hour = rest // 3600, min = rest % 3600 // 60, sec = rest % 60, wday = (days + 4) % 7 + 1,
	}
end

-- "2026-12-22 23:35" as local time, in seconds since 1970 as though it were UTC; or nil.
local function typed_time(text)
	local year, month, day, hour, min = text:match("^%s*(%d%d%d%d)%-(%d%d?)%-(%d%d?)%s+(%d%d?):(%d%d)%s*$")
	if not year then
		return nil
	end
	year, month, day = math.tointeger(year), math.tointeger(month), math.tointeger(day)
	hour, min = math.tointeger(hour), math.tointeger(min)
	if month < 1 or month > 12 or hour > 23 or min > 59 or year < 2005 or year > 2098 then
		return nil
	end
	local time = days_of(year, month, day) * 86400 + hour * 3600 + min * 60
	-- A day the month hasn't comes back as another.
	local back = date_of(time)
	return back.month == month and back.day == day and time or nil
end

local function offset_text(minutes)
	if minutes == 0 then
		return "UTC"
	end
	local size = math.abs(minutes)
	return ("UTC%s%d%s"):format(minutes < 0 and "-" or "+", size // 60, size % 60 ~= 0 and (":%02d"):format(size % 60) or "")
end

local function time_text(clock)
	local at = date_of(clock.time + clock.offset * 60)
	local text
	if lumen.setting("clock") == "12h" then
		text = ("%d:%02d:%02d %s"):format((at.hour + 11) % 12 + 1, at.min, at.sec, at.hour < 12 and "AM" or "PM")
	else
		text = ("%02d:%02d:%02d"):format(at.hour, at.min, at.sec)
	end
	return ("%s, %s %d %s %d"):format(text, DAYS[at.wday], at.day, MONTHS[at.month], at.year)
end

local function span_text(seconds)
	local size = math.abs(seconds)
	if size < 120 then
		return ("%.0f s"):format(size)
	elseif size < 7200 then
		return ("%.0f minutes"):format(size / 60)
	elseif size < 172800 then
		return ("%.0f hours"):format(size / 3600)
	end
	return ("%.0f days"):format(size / 86400)
end

local function same_rule(a, b)
	if not a or not b then
		return a == b
	end
	for i = 1, 4 do
		if a[i] ~= b[i] then
			return false
		end
	end
	return true
end

-- The list's zone the console is set to, or nil: one set elsewhere can have other names or an older rule.
local function current_zone(zone)
	for _, known in ipairs(zones) do
		if zone and known.offset == zone.offset and known.name == zone.name and
			same_rule(known.summer_starts, zone.summer_starts) and same_rule(known.summer_ends, zone.summer_ends) then
			return known
		end
	end
end

-- NTP

-- An answer to the request sent with cookie: the server's time as it sent it, in seconds since 1970, or nil and why;
-- and whether it wasn't an answer to that at all, so the right one may yet come.
local function read_answer(data, cookie)
	if #data < 48 then
		return nil, "a short answer", true
	end
	local first, stratum = data:byte(1, 2)
	if data:sub(25, 32) ~= cookie or first & 7 ~= 4 then
		return nil, "an answer to something else", true
	elseif first >> 6 == 3 or stratum == 0 or stratum > 15 then
		return nil, "the server doesn't know the time"
	end
	local seconds, fraction = string.unpack(">I4I4", data, 41)
	if seconds < NTP_EPOCH then
		seconds = seconds + NTP_ERA
	end
	local time = seconds - NTP_EPOCH + fraction / NTP_ERA
	if time < EARLIEST then
		return nil, "the server's time is long past"
	end
	return time
end

-- The time from one server ("name" or "name:port"), now, in seconds since 1970; or nil and why. Inside a task.
local function ask(server)
	local host, port = server:match("^(.-):(%d+)$")
	host, port = host or server, math.tointeger(port) or PORT
	local address, err = host, nil
	if not host:match("^%d+%.%d+%.%d+%.%d+$") then
		address, err = lumen.resolve(host)
		if not address then
			return nil, err
		end
	end
	local udp = require("socket").udp()
	if not udp then
		return nil, "no socket"
	end
	udp:settimeout(0)
	-- Only that server's answers come, and only one with the random time sent is taken.
	local ok
	ok, err = udp:setpeername(address, port)
	if not ok then
		udp:close()
		return nil, err
	end
	local cookie = string.pack(">I4I4", math.random(0, 0xFFFFFFFF), math.random(0, 0xFFFFFFFF))
	local sent = lumen.now()
	-- Version 4, from a client.
	udp:send(string.char(0x23) .. ("\0"):rep(39) .. cookie)
	local time
	local waiting = true
	err = "no answer"
	while waiting and lumen.now() - sent < ANSWER_MS do
		if lumen.wait_socket(udp, false, ANSWER_MS - (lumen.now() - sent)) then
			local data, why = udp:receive()
			if data then
				time, err, waiting = read_answer(data, cookie)
			else
				err = why
				lumen.sleep(50)
			end
		end
	end
	local took = (lumen.now() - sent) / 1000
	udp:close()
	-- Half the way there and back since the server sent it.
	return time and time + took / 2, err
end

local show

-- Asks for the time and sets the clock to it when it's further off than CLOSE_S. Inside a task. by_hand: the player
-- asked, and is told however it went.
local function sync(by_hand)
	if syncing then
		return
	end
	syncing = true
	last = "asking..."
	show()
	local servers = settings.server ~= "" and { settings.server } or SERVERS
	local time, why
	for _, server in ipairs(servers) do
		time, why = ask(server)
		if time then
			lumen.log("the time from", server)
			break
		end
		lumen.log(server, why)
	end
	if not time then
		last = "no answer: " .. tostring(why)
		if by_hand then
			lumen.notify("Clock: " .. last)
		end
	else
		local off = lumen.clock().time - time
		if math.abs(off) < CLOSE_S then
			last = "the clock was right"
			lumen.log(last)
			if by_hand then
				lumen.notify("Clock: it was right")
			end
		else
			local ok, err = lumen.set_time(time)
			last = ok and ("it was %s %s, now right"):format(span_text(off), off < 0 and "slow" or "fast") or tostring(err)
			lumen.log(last)
			if ok or by_hand then
				lumen.notify("Clock: " .. last)
			end
		end
	end
	syncing = false
	show()
end

-- The page

local function set_zone(zone, summer_on)
	local ok, err = lumen.set_time_zone({
		offset = zone.offset, name = zone.name, summer_name = zone.summer_name, summer_shift = zone.summer_shift,
		summer_starts = zone.summer_starts, summer_ends = zone.summer_ends, summer_on = summer_on,
	})
	if not ok then
		lumen.notify("Clock: " .. tostring(err))
	end
	return ok
end

local function choose_zone()
	local now = current_zone(lumen.clock().zone)
	local items = {}
	for i, zone in ipairs(zones) do
		items[i] = {
			label = zone.label, detail = (zone == now and "now \u{B7} " or "") .. offset_text(zone.offset),
			action = function(_, list)
				local zone_now = lumen.clock().zone
				-- Summer time turned off stays off, in a zone that has it.
				if set_zone(zone, not (zone_now and zone_now.summer_on == false)) then
					list:close()
					show()
				end
			end,
		}
	end
	lumen.page({ title = "Time zone", items = items })
end

local function type_time()
	lumen.spawn(function()
		local clock = lumen.clock()
		local at = date_of(clock.time + clock.offset * 60)
		local text = lumen.ask("The date and time, as 2026-12-31 21:05",
			("%04d-%02d-%02d %02d:%02d"):format(at.year, at.month, at.day, at.hour, at.min), 20)
		if not text then
			return
		end
		local time = typed_time(text)
		if not time then
			lumen.notify("Clock: that isn't a date and time like 2026-12-31 21:05")
			return
		end
		-- By today's offset, then by the one the zone has at that time, which summer time can make another.
		local ok, err = lumen.set_time(time - clock.offset * 60)
		local offset = lumen.clock().offset
		if ok and offset ~= clock.offset then
			ok, err = lumen.set_time(time - offset * 60)
		end
		lumen.notify(ok and "Clock: set" or "Clock: " .. tostring(err))
		show()
	end)
end

local function items()
	local clock = lumen.clock()
	local zone = clock.zone
	local known = current_zone(zone)
	local zone_text = "not known"
	if zone then
		zone_text = (known and known.label or zone.name) .. " \u{B7} " .. offset_text(zone.offset)
	end
	local list = { { label = "Time", detail = time_text(clock) } }
	if not clock.can_set then
		list[2] = { label = "Time zone", detail = zone_text }
		list[3] = { label = "Setting them from Lumen", detail = "not on this system" }
		return list
	end
	-- The Xbox 360's can only be read so far; its own dashboard sets it.
	list[2] = { label = "Time zone", detail = zone_text, action = clock.can_set_zone and choose_zone or nil }
	if clock.can_set_zone and zone and zone.summer_on ~= nil then
		local detail = zone.summer_on and (clock.offset ~= zone.offset and "On, and it's summer time now" or "On") or "Off"
		list[#list + 1] = { label = "Summer time", detail = detail, action = function()
			set_zone(zone, not zone.summer_on)
			show()
		end }
	end
	list[#list + 1] = { label = "Set it from the internet", detail = last, action = function()
		lumen.spawn(sync, true)
	end }
	list[#list + 1] = { label = "Set it when Lumen starts", detail = settings.at_start and "Yes" or "No", action = function()
		settings.at_start = not settings.at_start
		show()
	end }
	list[#list + 1] = { label = "Set it by hand", action = type_time }
	return list
end

function show()
	if page and page:is_open() then
		page:set_items(items())
	end
end

lumen.about({ description = "The console's clock and time zone, set from the internet, a list or by hand", version = lumen.version, author = "Lumen" })

lumen.menu("Clock", function()
	page = lumen.page({ title = "Clock", items = items() })
	local mine = page
	lumen.spawn(function()
		while mine:is_open() do
			show()
			lumen.sleep(1000)
		end
	end)
end, { area = "system" })

-- By itself, once the network is up, unless a setting says not to.
lumen.spawn(function()
	if not lumen.clock().can_set or not settings.at_start or lumen.setting("online") ~= "yes" then
		return
	end
	local until_ms = lumen.now() + NETWORK_MS
	while not lumen.address() do
		if lumen.now() >= until_ms then
			return
		end
		lumen.sleep(500)
	end
	sync(false)
end)
