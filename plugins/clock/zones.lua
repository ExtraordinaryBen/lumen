-- The time zones the clock plugin offers, west to east, with the summer time each keeps in 2026: the consoles store a
-- rule and work the days out, and their own dashboards' rules are older (the US changed its days in 2007). A rule is
-- { month, week, day, hour }: the week'th such day of the month, 5 the last, Sunday 0, at that hour of the local time
-- it ends. Names are up to four characters, as the consoles store them.
local US = { starts = { 3, 2, 0, 2 }, ends = { 11, 1, 0, 2 } }
-- The EU changes everywhere at 01:00 UTC.
local WEST_EU = { starts = { 3, 5, 0, 1 }, ends = { 10, 5, 0, 2 } }
local MID_EU = { starts = { 3, 5, 0, 2 }, ends = { 10, 5, 0, 3 } }
local EAST_EU = { starts = { 3, 5, 0, 3 }, ends = { 10, 5, 0, 4 } }
local AUSTRALIA = { starts = { 10, 1, 0, 2 }, ends = { 4, 1, 0, 3 } }
local NEW_ZEALAND = { starts = { 9, 5, 0, 2 }, ends = { 4, 1, 0, 3 } }

local zones = {}
local function zone(label, hours, name, summer_name, rule)
	zones[#zones + 1] = {
		label = label, offset = math.tointeger(hours * 60), name = name, summer_name = summer_name,
		summer_shift = rule and 60, summer_starts = rule and rule.starts, summer_ends = rule and rule.ends,
	}
end

zone("Samoa (American), Midway", -11, "SST")
zone("Hawaii", -10, "HST")
zone("Alaska", -9, "AKST", "AKDT", US)
zone("Pacific (US and Canada)", -8, "PST", "PDT", US)
zone("Arizona", -7, "MST")
zone("Mountain (US and Canada)", -7, "MST", "MDT", US)
zone("Central (US and Canada)", -6, "CST", "CDT", US)
zone("Mexico City, Central America", -6, "CST")
zone("Saskatchewan", -6, "CST")
zone("Eastern (US and Canada)", -5, "EST", "EDT", US)
zone("Bogota, Lima, Jamaica", -5, "EST")
zone("Atlantic (Canada)", -4, "AST", "ADT", US)
zone("Caracas, La Paz, Puerto Rico", -4, "AST")
zone("Newfoundland", -3.5, "NST", "NDT", US)
zone("Buenos Aires, Brasilia", -3, "BRT")
zone("South Georgia", -2, "GST")
zone("Azores", -1, "AZOT", "AZOS", { starts = { 3, 5, 0, 0 }, ends = { 10, 5, 0, 1 } })
zone("Cape Verde", -1, "CVT")
zone("UTC, Iceland, Ghana", 0, "UTC")
zone("London, Dublin, Lisbon", 0, "GMT", "BST", WEST_EU)
zone("Paris, Berlin, Rome, Madrid", 1, "CET", "CEST", MID_EU)
zone("Lagos, Algiers", 1, "WAT")
zone("Athens, Helsinki, Kyiv", 2, "EET", "EEST", EAST_EU)
zone("Johannesburg, Harare", 2, "SAST")
zone("Moscow, Istanbul, Riyadh, Nairobi", 3, "MSK")
zone("Tehran", 3.5, "IRST")
zone("Dubai, Baku", 4, "GST")
zone("Kabul", 4.5, "AFT")
zone("Karachi, Tashkent, Almaty", 5, "PKT")
zone("India, Sri Lanka", 5.5, "IST")
zone("Kathmandu", 5.75, "NPT")
zone("Dhaka", 6, "BST")
zone("Yangon", 6.5, "MMT")
zone("Bangkok, Jakarta, Hanoi", 7, "ICT")
zone("Beijing, Singapore, Manila", 8, "CST")
zone("Perth", 8, "AWST")
zone("Tokyo, Seoul", 9, "JST")
zone("Darwin", 9.5, "ACST")
zone("Adelaide", 9.5, "ACST", "ACDT", AUSTRALIA)
zone("Brisbane, Guam", 10, "AEST")
zone("Sydney, Melbourne, Hobart", 10, "AEST", "AEDT", AUSTRALIA)
zone("Solomon Islands, Noumea", 11, "SBT")
zone("Auckland", 12, "NZST", "NZDT", NEW_ZEALAND)
zone("Fiji", 12, "FJT")
zone("Tonga, Samoa", 13, "TOT")
zone("Kiribati (Line Islands)", 14, "LINT")
return zones
