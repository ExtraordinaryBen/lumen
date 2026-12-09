-- hello: the smallest tour of Lumen's plugin API (docs/PLUGINS.md). Adds "Hello" to Settings: a page with a
-- clock that ticks, a notification, a task that counts without stopping the dashboard, and a count of how many times
-- it's been opened, saved across starts with lumen.store.

lumen.about({ description = "A tour of the plugin API in one page", version = "1.1", author = "Lumen" })

local function open()
	-- Saved in lumen.db as this plugin's own, so it's still there after Lumen starts again.
	local opened = lumen.store.get("opened", 0) + 1
	lumen.store.set("opened", opened)
	local clock
	local page = lumen.page({
		title = "Hello",
		items = {},
		-- B: stop the clock, then let the page close.
		on_back = function()
			clock:cancel()
			return false
		end,
	})

	local function items()
		return {
			{ label = "Say hello", action = function() lumen.notify("Hello from " .. PLUGIN.name) end },
			{
				label = "Count to three",
				action = function()
					lumen.spawn(function()
						for i = 1, 3 do
							lumen.notify(tostring(i))
							lumen.sleep(1000)
						end
					end)
				end,
			},
			{ label = "Time", detail = os.date("%H:%M:%S") },
			{ label = "Lumen", detail = lumen.version .. " on " .. lumen.platform },
			{ label = "Games in the library", detail = tostring(#lumen.games()) },
			{ label = "Times this page has been opened", detail = tostring(opened) },
		}
	end

	page:set_items(items())
	clock = lumen.every(1000, function()
		if page:is_open() then
			page:set_items(items())
		end
	end)
end

lumen.menu("Hello", open)
lumen.log("hello plugin loaded")
