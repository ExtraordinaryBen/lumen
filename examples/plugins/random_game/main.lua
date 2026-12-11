-- random_game: can't decide what to play? This picks a game for you. The plugin docs/PLUGINS.md's walkthrough builds,
-- step by step; copy this folder to plugins\random_game\ beside lumen.xex to use it.
--
-- It shows most of what a plugin does: an entry in Menu > Plugins (lumen.menu), a page whose items do things (lumen.page),
-- the library (lumen.games), starting a game (lumen.launch), values that last across starts (lumen.store), an action
-- on every game's page (lumen.game_action), and what the Plugins page says of it (lumen.about).

lumen.about({
	description = "Picks a game for you to play, of any kind or one you choose",
	version = "1.1",
	author = "Lumen's examples",
})

local format = require("format")

-- The kinds a pick can be limited to, in the order A goes through them.
local KINDS = {
	{ kind = nil, label = "Any kind" },
	{ kind = "god", label = "Games on Demand" },
	{ kind = "arcade", label = "Arcade" },
	{ kind = "xbox", label = "Original Xbox" },
	{ kind = "xex", label = "Folder games" },
}

-- How many of the last picks aren't picked again, so it doesn't keep landing on the same few.
local REMEMBERED = 5

-- The games of the chosen kind, leaving out the disc in the drive, which comes and goes.
local function candidates(kind)
	local games = {}
	for _, game in ipairs(lumen.games()) do
		if game.kind ~= "disc" and (kind == nil or game.kind == kind) then
			games[#games + 1] = game
		end
	end
	return games
end

-- A game picked at random, preferring one that isn't among the last few picked.
local function pick(kind)
	local games = candidates(kind)
	if #games == 0 then
		return nil
	end
	local recent = lumen.store.get("recent", {})
	local fresh = {}
	for _, game in ipairs(games) do
		local seen = false
		for _, path in ipairs(recent) do
			seen = seen or path == game.path
		end
		if not seen then
			fresh[#fresh + 1] = game
		end
	end
	local pool = #fresh > 0 and fresh or games
	local game = pool[math.random(#pool)]
	table.insert(recent, 1, game.path)
	recent[REMEMBERED + 1] = nil
	lumen.store.set("recent", recent)
	return game
end

local function open()
	local choice = lumen.store.get("kind_index", 1)
	if not KINDS[choice] then
		choice = 1
	end
	local page
	local game = pick(KINDS[choice].kind)

	-- The page's items, made again whenever the pick or the kind changes.
	local function items()
		local kind = KINDS[choice]
		local list = {}
		if game then
			list[#list + 1] = { label = game.name, detail = game.title_id and ("Title " .. game.title_id) or "" }
			list[#list + 1] = {
				label = "Start it",
				action = function()
					local ok, err = lumen.launch(game.path)
					if not ok and err then
						lumen.notify("Can't start " .. game.name .. ": " .. err)
					end
				end,
			}
		end
		list[#list + 1] = {
			label = "Pick another",
			detail = format.count(#candidates(kind.kind), "game"),
			action = function()
				game = pick(kind.kind)
				page:set_items(items())
			end,
		}
		list[#list + 1] = {
			label = "Kind",
			detail = kind.label,
			action = function()
				choice = choice % #KINDS + 1
				lumen.store.set("kind_index", choice)
				game = pick(KINDS[choice].kind)
				page:set_items(items())
			end,
		}
		return list
	end

	page = lumen.page({
		title = "Random game",
		items = items(),
		empty = "No games to pick from.",
	})
	if not game then
		page:set_title("Random game: none of this kind")
	end
end

lumen.menu("Random game", open)

-- On every game's page (Y on a game): a random game of the same kind, to try something like what you're looking at.
lumen.game_action("Pick another like this", function(game)
	local others = {}
	for _, other in ipairs(candidates(game.kind)) do
		if other.path ~= game.path then
			others[#others + 1] = other
		end
	end
	if #others == 0 then
		return lumen.notify("No other game of its kind")
	end
	local pick = others[math.random(#others)]
	lumen.page({ title = "Like " .. game.name, items = {
		{ label = pick.name, detail = pick.title_id and ("Title " .. pick.title_id) or "" },
		{ label = "Start it", action = function() lumen.launch(pick.path) end },
	} })
end, function(game)
	return game.kind ~= "disc"
end)
