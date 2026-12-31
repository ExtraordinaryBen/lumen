-- netcheck: LuaSocket and lumen.http on the console. "Network check" in Menu > System runs each check in a task, showing
-- the results as they come and logging PASS or FAIL lines, so the log alone says what works. Nothing runs at
-- start-up: the checks block for up to a few seconds each (the HTTPS one most), which held up Lumen's first frames.

local socket = require("socket")

local TIMEOUT_MS = 3000
local BROADCAST_PORT = 49800

local results = {}
local running = false
local page

local function record(name, ok, detail)
	results[#results + 1] = { name = name, ok = ok, detail = detail or "" }
	lumen.log((ok and "PASS: " or "FAIL: ") .. name .. (detail and detail ~= "" and (" (" .. detail .. ")") or ""))
end

-- Waits for fn() to return something other than nil, giving the dashboard a frame between tries.
local function poll(fn, timeout_ms)
	local deadline = lumen.now() + timeout_ms
	while true do
		local value, err = fn()
		if value then
			return value
		end
		if err and err ~= "timeout" and err ~= "Operation already in progress" then
			return nil, err
		end
		if lumen.now() >= deadline then
			return nil, "timed out"
		end
		lumen.sleep(0)
	end
end

local function check_udp_broadcast()
	local udp, err = socket.udp()
	if not udp then
		return record("UDP socket", false, err)
	end
	record("UDP socket", true)
	local ok
	ok, err = udp:setsockname("*", 0)
	if not ok then
		udp:close()
		return record("UDP bind", false, err)
	end
	ok, err = udp:setoption("broadcast", true)
	if not ok then
		udp:close()
		return record("UDP broadcast option", false, err)
	end
	local sent
	sent, err = udp:sendto("lumen netcheck", "255.255.255.255", BROADCAST_PORT)
	record("UDP broadcast send", sent ~= nil, err)
	udp:close()
end

-- A socket listening on every address, a client connecting to it at host without blocking, and a line each way. On
-- every address because the 360 can't bind 127.0.0.1 or its own address (xsdk docs/GUIDE.md, "Loopback"); a listener
-- on 0.0.0.0 takes connections to either.
local function check_tcp(host, label)
	local server, err = socket.tcp()
	if not server then
		return record("TCP " .. label, false, err)
	end
	server:setoption("reuseaddr", true)
	local ok
	ok, err = server:bind("0.0.0.0", 0)
	if ok then
		ok, err = server:listen(4)
	end
	if not ok then
		server:close()
		return record("TCP " .. label .. " listen", false, err)
	end
	server:settimeout(0)
	local _, port = server:getsockname()

	local client = socket.tcp()
	client:settimeout(0)
	client:connect(host, port)
	local conn
	conn, err = poll(function() return server:accept() end, TIMEOUT_MS)
	if not conn then
		client:close()
		server:close()
		return record("TCP " .. label .. " connect", false, err)
	end
	conn:settimeout(0)
	lumen.wait_socket(client, true, TIMEOUT_MS)
	client:send("ping\n")
	local line
	line, err = poll(function() return conn:receive("*l") end, TIMEOUT_MS)
	if line == "ping" then
		conn:send("pong\n")
		line, err = poll(function() return client:receive("*l") end, TIMEOUT_MS)
	end
	record("TCP " .. label .. " round trip", line == "pong", line ~= "pong" and (err or tostring(line)) or ("port " .. port))
	conn:close()
	client:close()
	server:close()
end

local function check_dns()
	-- XAM's DNS through lumen.resolve, which looks up on a thread of its own: LuaSocket's socket.dns.toip would hold
	-- the dashboard up for as long as the lookup takes.
	local ip, err = lumen.resolve("example.com")
	record("DNS example.com", ip ~= nil, ip or err)
end

-- HTTPS through lumen.http, its certificates checked against cacert.pem: a good one, and an expired one refused.
local function check_https()
	local response, err = lumen.http("https://example.com/", { timeout_ms = 15000 })
	record("HTTPS example.com", response ~= nil and response.status == 200,
		response and ("status " .. response.status) or err)
	response, err = lumen.http("https://expired.badssl.com/", { timeout_ms = 15000 })
	record("HTTPS refuses an expired certificate", response == nil, response and ("status " .. response.status) or err)
end

local run_all

local function refresh()
	if not (page and page:is_open()) then
		return
	end
	local items = {
		{ label = running and "Running..." or (#results > 0 and "Run the checks again" or "Run the checks"), action = function() if not running then lumen.spawn(run_all) end end },
	}
	for _, result in ipairs(results) do
		items[#items + 1] = { label = result.name, detail = (result.ok and "passed" or "failed") ..
			(result.detail and result.detail ~= "" and " \u{B7} " .. result.detail or "") }
	end
	page:set_items(items)
end

function run_all()
	running = true
	results = {}
	refresh()
	record("LuaSocket", socket._VERSION ~= nil, socket._VERSION)
	local address = lumen.address()
	record("IP address", address ~= nil, address or "none")
	check_udp_broadcast()
	refresh()
	check_tcp("127.0.0.1", "loopback")
	refresh()
	if address then
		check_tcp(address, "on the LAN address")
		refresh()
		check_dns()
		refresh()
		check_https()
	end
	local passed = 0
	for _, result in ipairs(results) do
		passed = passed + (result.ok and 1 or 0)
	end
	lumen.log(("checks: %d passed, %d failed"):format(passed, #results - passed))
	running = false
	refresh()
end

lumen.about({ description = "Checks that sockets, DNS and HTTPS work on this console, from Menu > System > Network check", version = lumen.version, author = "Lumen" })

-- Opened the first time, the checks run; after that the page shows the last results, with a line to run them again.
lumen.menu("Network check", function()
	page = lumen.page({ title = "Network check", items = {} })
	refresh()
	if not running and #results == 0 then
		lumen.spawn(run_all)
	end
end, { area = "system" })
