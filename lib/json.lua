-- json: JSON text read as Lua values, and Lua values written as JSON, for plugins (require "json"). Read: objects as
-- tables with string keys, arrays as sequences, numbers as integers where they're whole, true and false, and null as
-- nil (a hole, in an array). Written: a table with only keys 1 to n is an array, an empty table an empty array, any
-- other table an object, its keys as strings, in sorted order so the same value always gives the same text.
--
--   local json = require("json")
--   local value, err = json.decode(text)
--   local text, err = json.encode({ name = "Halo 3", players = { 1, 2 } })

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

local encode_value

local named = { ['"'] = '\\"', ["\\"] = "\\\\", ["\b"] = "\\b", ["\f"] = "\\f", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t" }

local function encode_string(s)
	local escaped = s:gsub('[%c"\\]', function(c)
		return named[c] or ("\\u%04x"):format(c:byte())
	end)
	return '"' .. escaped .. '"'
end

-- Whether t's keys are exactly 1 to n.
local function is_array(t)
	local n = 0
	for _ in pairs(t) do
		n = n + 1
	end
	for i = 1, n do
		if t[i] == nil then
			return false
		end
	end
	return true
end

function encode_value(value, seen)
	local kind = type(value)
	if value == nil then
		return "null"
	elseif kind == "boolean" then
		return tostring(value)
	elseif kind == "number" then
		if value ~= value or value == math.huge or value == -math.huge then
			error("can't write " .. tostring(value) .. " as JSON")
		end
		return math.type(value) == "integer" and tostring(value) or ("%.17g"):format(value)
	elseif kind == "string" then
		return encode_string(value)
	elseif kind == "table" then
		if seen[value] then
			error("a table that holds itself can't be written as JSON")
		end
		seen[value] = true
		local parts = {}
		if is_array(value) then
			for i, item in ipairs(value) do
				parts[i] = encode_value(item, seen)
			end
			seen[value] = nil
			return "[" .. table.concat(parts, ",") .. "]"
		end
		local keys = {}
		for key in pairs(value) do
			local key_kind = type(key)
			if key_kind ~= "string" and key_kind ~= "number" then
				error("a " .. key_kind .. " key can't be written as JSON")
			end
			keys[#keys + 1] = tostring(key)
		end
		table.sort(keys)
		for i, key in ipairs(keys) do
			local item = value[key]
			if item == nil then
				item = value[tonumber(key)]
			end
			parts[i] = encode_string(key) .. ":" .. encode_value(item, seen)
		end
		seen[value] = nil
		return "{" .. table.concat(parts, ",") .. "}"
	end
	error("a " .. kind .. " can't be written as JSON")
end

-- value as JSON text, or nil and why (a function, a table that holds itself, NaN).
function json.encode(value)
	local ok, text = pcall(encode_value, value, {})
	if ok then
		return text
	end
	return nil, (tostring(text):gsub("^.-:%d+: ", ""))
end

return json
