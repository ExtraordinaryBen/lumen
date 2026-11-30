-- json: JSON text read as Lua values, for plugins (require "json"): objects as tables with string keys, arrays as
-- sequences, numbers as integers where they're whole, true and false, and null as nil (a hole, in an array).
--
--   local json = require("json")
--   local value, err = json.decode(text)

local json = {}

local decode_value

local escapes = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b", f = "\f", n = "\n", r = "\r", t = "\t" }

local function skip(text, pos)
	return text:find("[^ \t\r\n]", pos) or #text + 1
end

local function decode_string(text, pos)
	local parts = {}
	pos = pos + 1
	while true do
		local stop = text:find('["\\]', pos)
		if not stop then
			error("a string doesn't end")
		end
		parts[#parts + 1] = text:sub(pos, stop - 1)
		if text:sub(stop, stop) == '"' then
			return table.concat(parts), stop + 1
		end
		local e = text:sub(stop + 1, stop + 1)
		if e == "u" then
			local hex = text:match("^%x%x%x%x", stop + 2)
			if not hex then
				error("a bad \\u escape")
			end
			parts[#parts + 1] = utf8.char(tonumber(hex, 16))
			pos = stop + 6
		elseif escapes[e] then
			parts[#parts + 1] = escapes[e]
			pos = stop + 2
		else
			error("a bad escape")
		end
	end
end

local function decode_list(text, pos, close, item)
	pos = skip(text, pos + 1)
	if text:sub(pos, pos) == close then
		return pos + 1
	end
	while true do
		pos = skip(text, item(pos))
		local c = text:sub(pos, pos)
		if c == close then
			return pos + 1
		elseif c ~= "," then
			error("expected ',' or '" .. close .. "' at " .. pos)
		end
		pos = skip(text, pos + 1)
	end
end

decode_value = function(text, pos)
	pos = skip(text, pos)
	local c = text:sub(pos, pos)
	if c == "{" then
		local object = {}
		pos = decode_list(text, pos, "}", function(at)
			if text:sub(at, at) ~= '"' then
				error("expected a key at " .. at)
			end
			local key
			key, at = decode_string(text, at)
			at = skip(text, at)
			if text:sub(at, at) ~= ":" then
				error("expected ':' at " .. at)
			end
			object[key], at = decode_value(text, at + 1)
			return at
		end)
		return object, pos
	elseif c == "[" then
		local array, n = {}, 0
		pos = decode_list(text, pos, "]", function(at)
			n = n + 1
			array[n], at = decode_value(text, at)
			return at
		end)
		return array, pos
	elseif c == '"' then
		return decode_string(text, pos)
	end
	if text:sub(pos, pos + 3) == "true" then
		return true, pos + 4
	elseif text:sub(pos, pos + 4) == "false" then
		return false, pos + 5
	elseif text:sub(pos, pos + 3) == "null" then
		return nil, pos + 4
	end
	local number = text:match("^-?%d+%.?%d*[eE]?[-+]?%d*", pos)
	if not number or number == "" then
		error("unexpected '" .. c .. "' at " .. pos)
	end
	return math.tointeger(tonumber(number)) or tonumber(number), pos + #number
end

function json.decode(text)
	local ok, value = pcall(decode_value, text or "", 1)
	if ok then
		return value
	end
	return nil, value
end

return json
