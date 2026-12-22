-- socktest: LuaSocket on the original Xbox, for tools/ogxbox/test-net.sh luasocket. Connects to the host through xemu's NAT
-- (10.0.2.2), sends a line over TCP and reads the answer, sends a datagram, and logs PASS or FAIL lines.
local socket = require("socket")
local HOST, TCP_PORT, UDP_PORT = "10.0.2.2", 49900, 49901

local function wait(fn, timeout_ms)
	local deadline = lumen.now() + timeout_ms
	while lumen.now() < deadline do
		local a, b, c = fn()
		if a then return a, b, c end
		lumen.sleep(50)
	end
end

lumen.spawn(function()
	lumen.sleep(9000) -- the network comes up on its own thread, about 7 s after start
	local tcp = socket.tcp()
	tcp:settimeout(0)
	lumen.log("connect:", tostring(select(2, tcp:connect(HOST, TCP_PORT))))
	local last
	local ok = wait(function()
		local n, err = tcp:send("hello from lua\n")
		last = tostring(n) .. " " .. tostring(err)
		if n then return true end
	end, 8000)
	lumen.log(ok and "PASS: tcp send" or ("FAIL: tcp send " .. tostring(last)))
	local line = wait(function() local l = tcp:receive("*l") return l end, 5000)
	lumen.log(line == "pong" and "PASS: tcp receive" or ("FAIL: tcp receive " .. tostring(line)))
	tcp:close()

	local udp = socket.udp()
	udp:settimeout(0)
	local sent, err = udp:sendto("datagram", HOST, UDP_PORT)
	lumen.log(sent and "PASS: udp sendto" or ("FAIL: udp sendto " .. tostring(err)))
	local t = socket.gettime()
	lumen.log(t > 0 and "PASS: gettime" or "FAIL: gettime")
	local ok2, v = pcall(function() return require("socket.url").parse("http://a.b:81/c?d=e").port end)
	lumen.log((ok2 and v == "81") and "PASS: socket.url" or ("FAIL: socket.url " .. tostring(v)))
end)
