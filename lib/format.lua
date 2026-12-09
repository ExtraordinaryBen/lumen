-- format: text for numbers, as Lumen's pages show them, for plugins (require "format").
--
--   local format = require("format")
--   format.size(3200000)        --> "3.1 MB"
--   format.duration(125)        --> "2m 5s"
--   format.count(1, "game")     --> "1 game"; format.count(3, "game") --> "3 games"
--   format.count(2, "match", "matches") --> "2 matches"

local format = {}

-- Bytes as B, KB, MB or GB, in 1024s.
function format.size(bytes)
	bytes = bytes or 0
	if bytes < 1024 then
		return ("%d B"):format(bytes)
	elseif bytes < 1024 * 1024 then
		return ("%.1f KB"):format(bytes / 1024)
	elseif bytes < 1024 * 1024 * 1024 then
		return ("%.1f MB"):format(bytes / (1024 * 1024))
	end
	return ("%.2f GB"):format(bytes / (1024 * 1024 * 1024))
end

-- Seconds as "45s", "2m 5s" or "1h 4m"; "--" for nil (not known yet).
function format.duration(seconds)
	if not seconds then
		return "--"
	end
	seconds = math.floor(seconds)
	if seconds < 60 then
		return ("%ds"):format(seconds)
	elseif seconds < 3600 then
		return ("%dm %ds"):format(seconds // 60, seconds % 60)
	end
	return ("%dh %dm"):format(seconds // 3600, seconds % 3600 // 60)
end

-- n and the word for it, the plural word (an s added unless given) for any n but 1.
function format.count(n, word, plural)
	n = n or 0
	return ("%d %s"):format(n, n == 1 and word or (plural or word .. "s"))
end

return format
