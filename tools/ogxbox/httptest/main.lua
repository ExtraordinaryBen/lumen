-- httptest: lumen.http on the original Xbox, for tools/ogxbox/test-net.sh http. Fetches from the host through xemu's NAT
-- (10.0.2.2, tools/ogxbox/http_test.py) over plain HTTP, downloads a file with `to`, and fetches an HTTPS page from the
-- internet (checked against cacert.pem and the console's clock) when the host has a connection; it logs PASS or FAIL.
local BASE = "http://10.0.2.2:49920"

lumen.spawn(function()
	lumen.sleep(9000) -- the network comes up on its own thread, about 7 s after start
	local r, err = lumen.http(BASE .. "/hello")
	lumen.log((r and r.status == 200 and r.body == "hello" and r.headers["x-test"] == "yes") and "PASS: http get"
		or ("FAIL: http get " .. tostring(err or (r and r.status))))
	r, err = lumen.http(BASE .. "/big")
	lumen.log((r and #r.body == 65536) and "PASS: http 64 KB body" or ("FAIL: http 64 KB body " .. tostring(err or (r and #r.body))))
	r, err = lumen.http(BASE .. "/echo", { method = "POST", body = "posted", headers = { ["X-Thing"] = "abc" } })
	lumen.log((r and r.body == "POST abc posted") and "PASS: http post" or ("FAIL: http post " .. tostring(err or (r and r.body))))
	r, err = lumen.http(BASE .. "/file", { to = "E:\\httptest.bin" })
	lumen.log((r and r.status == 200) and "PASS: http download" or ("FAIL: http download " .. tostring(err)))
	r, err = lumen.http(BASE .. "/missing")
	lumen.log((r and r.status == 404) and "PASS: http 404" or ("FAIL: http 404 " .. tostring(err)))
	local ip, rerr = lumen.resolve("example.com")
	lumen.log(ip and ("PASS: dns " .. ip) or ("SKIP: dns " .. tostring(rerr)))
	if ip then
		r, err = lumen.http("https://example.com/")
		lumen.log((r and r.status == 200 and r.body:find("Example Domain")) and "PASS: https" or ("FAIL: https " .. tostring(err or (r and r.status))))
	end
end)
