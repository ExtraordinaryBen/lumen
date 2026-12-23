-- clocktest: the clock, the time zone and the rest of the kernel's part of the plugin API on the original Xbox, for
-- tools/ogxbox/test-net.sh clock: sets them, starts the console again and checks they're still there, has plugins/clock
-- put the time right from the host's NTP server, then turns the console off. It logs PASS or FAIL.
local store = lumen.store
local function check(what, ok, ...)
	lumen.log((ok and "PASS: " or "FAIL: ") .. what, ...)
end
local function near(a, b)
	return math.abs(a - b) < 5
end
local PACIFIC = { offset = -480, name = "PST", summer_name = "PDT", summer_starts = { 3, 2, 0, 2 }, summer_ends = { 11, 1, 0, 2 } }

local stage = store.get("stage", 1)
store.set("stage", stage + 1)
lumen.spawn(function()
	lumen.sleep(1500)
	local clock, console = lumen.clock(), lumen.console()
	if stage == 1 then
		lumen.log("kernel", console.kernel, "language", console.language, "region", console.region, "tray", console.tray)
		local heat = console.temperatures
		lumen.log("temperatures", heat and heat.cpu, heat and heat.board)
		check("a new console's zone reads", clock.can_set and clock.zone ~= nil, clock.zone and clock.zone.name, clock.offset)
		-- 2027-07-04 19:30 UTC, summer in California.
		local ok, err = lumen.set_time(1814729400)
		check("the time is set", ok and near(lumen.clock().time, 1814729400), err)
		ok, err = lumen.set_time_zone(PACIFIC)
		clock = lumen.clock()
		check("the zone is set, in summer time", ok and clock.offset == -420 and clock.zone.name == "PST", err, clock.offset)
		-- The C library's idea, through nxdk's own reading of the settings.
		check("the page's clock agrees", os.date("%H:%M", 1814729400) == "12:30", os.date("%H:%M", 1814729400))
		check("os.time takes it back", os.time({ year = 2027, month = 7, day = 4, hour = 12, min = 30 }) == 1814729400 and
			os.time({ year = 2028, month = 2, day = 29, hour = 0 }) == os.time({ year = 2027, month = 14, day = 28, hour = 24 }))
		PACIFIC.summer_on = false
		check("summer time turns off", lumen.set_time_zone(PACIFIC) and lumen.clock().offset == -480 and
			os.date("%H:%M", 1814729400) == "11:30", os.date("%H:%M", 1814729400))
		PACIFIC.summer_on = true
		check("and on", lumen.set_time_zone(PACIFIC) and lumen.clock().offset == -420)
		-- xemu takes the request but doesn't move its tray, nor has it temperatures: those want a console.
		ok, err = lumen.set_tray("open")
		lumen.sleep(3000)
		if ok and lumen.console().tray == "open" then
			ok, err = lumen.set_tray("closed")
			lumen.sleep(3000)
			check("the tray opens and closes", ok and lumen.console().tray ~= "open", err, lumen.console().tray)
		else
			lumen.log("SKIP: the tray's request was", ok and "taken" or "refused", err, "and it's", lumen.console().tray)
		end
		lumen.power("restart")
	elseif stage == 2 then
		check("the time is kept through a restart", clock.time > 1814729400 and clock.time < 1814729400 + 300, clock.time)
		check("and the zone", clock.zone.name == "PST" and clock.zone.summer_name == "PDT" and clock.offset == -420 and
			clock.zone.summer_starts[1] == 3 and clock.zone.summer_starts[2] == 2 and clock.zone.summer_ends[1] == 11)
		-- plugins/clock sets it once the network is up. The host's server is a day ahead, so it's its time that's taken.
		local moved = false
		lumen.on("clock", function() moved = true end)
		for _ = 1, 60 do
			lumen.sleep(500)
			if moved then
				break
			end
		end
		clock = lumen.clock()
		check("plugins/clock sets the time from NTP", moved, ("%.1f"):format(clock.time))
		lumen.log("now off")
		lumen.power("off")
		lumen.log("FAIL: the console is still on")
	end
end)
if stage == 1 then
	-- plugins/clock waits for the network, so it leaves the clock alone until the restart.
	lumen.address = function() end
end
