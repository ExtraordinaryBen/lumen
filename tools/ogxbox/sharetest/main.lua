-- sharetest: for tools/ogxbox/test-share.sh. Starts the first game there is once Game Share has downloaded it, and logs how
-- it goes meanwhile. The game list is empty until then.
-- Meanwhile it asks Game Share for its peers, over loopback as the gameshare plugin does, and makes connections that fail,
-- which mustn't disturb the download.
lumen.spawn(function()
	local last
	while true do
		lumen.sleep(500)
		local node = lumen.gameshare()
		if node and node.running then
			local answer, why = lumen.http(node.api .. "/api/peers", { timeout_ms = 5000 })
			local _, refused = lumen.http("http://127.0.0.1:9/", { timeout_ms = 2000 })
			local now = (answer and "peers " .. answer.status or "no answer: " .. tostring(why)) .. "; closed port: " .. tostring(refused)
			now = now:gsub("%d+ ms", "")
			if now ~= last then
				lumen.log("sharetest: loopback", now)
				last = now
			end
		end
	end
end)
lumen.spawn(function()
	while true do
		lumen.sleep(3000)
		local game = lumen.games()[1]
		if game then
			lumen.log("sharetest: starting", game.kind, game.name, game.title_id, game.path)
			lumen.sleep(3000)
			lumen.log("sharetest: it didn't start", select(2, lumen.launch(game.path)))
			return
		end
	end
end)
