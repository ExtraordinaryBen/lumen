-- cdinfo: a music CD's album, artist, year and track titles from MusicBrainz, and its cover from the Cover Art Archive,
-- looked up by its disc ID as it goes in (docs/MUSIC.md, "Music CDs"). Lumen keeps what it finds in lumen.db, so a
-- CD is looked up once; its cover goes to covers\cd-<disc ID>.jpg beside lumen.xex. Nothing's fetched while the
-- "Covers and names online" setting is No.
--
-- MusicBrainz's data is CC0; it asks for at most one request a second, and a User-Agent naming the program.
-- sources.txt in this folder, when it's there, names other servers laid out the same way, a line each:
-- "musicbrainz = <url>", "coverart = <url>".

local json = require("json")

local AGENT = "Lumen/" .. lumen.version .. " ( Xbox 360 dashboard, cdinfo plugin )"
local GAP_MS = 1100

local sources = { musicbrainz = "https://musicbrainz.org/ws/2", coverart = "https://coverartarchive.org" }
local file = io.open(lumen.join(PLUGIN.dir, "sources.txt"), "rb")
if file then
	for line in file:lines() do
		local key, url = line:match("^%s*(%w+)%s*=%s*(.-)/*%s*$")
		if key and sources[key] and url ~= "" then
			sources[key] = url
		end
	end
	file:close()
end

local covers_dir = lumen.join(lumen.base, "covers")
-- Disc IDs looked up this run, found or not, so taking a CD out and putting it back doesn't ask again.
local asked = {}
local last_request = -GAP_MS

-- Inside a task: url's response, at most one a second. MusicBrainz says 503 when it's asked too often, from here or
-- from everyone: asked again after 2, 4 and 8 s.
local function get(url, options)
	options = options or {}
	options.headers = { ["User-Agent"] = AGENT, ["Accept"] = "application/json" }
	options.timeout_ms = options.timeout_ms or 20000
	local response, err
	for attempt = 1, 4 do
		local wait = last_request + GAP_MS - lumen.now()
		if wait > 0 then
			lumen.sleep(wait)
		end
		last_request = lumen.now()
		response, err = lumen.http(url, options)
		if not response or response.status ~= 503 or attempt == 4 then
			break
		end
		lumen.sleep(1000 * 2 ^ attempt)
	end
	return response, err
end

local function artist_of(credits)
	local parts = {}
	for _, credit in ipairs(credits or {}) do
		parts[#parts + 1] = (credit.name or "") .. (credit.joinphrase or "")
	end
	return table.concat(parts)
end

-- The release and the medium of it that's this disc: the one whose discs list its ID, else the first CD with as many
-- tracks.
local function choose(releases, disc_id, tracks)
	for _, release in ipairs(releases) do
		for _, medium in ipairs(release.media or {}) do
			for _, disc in ipairs(medium.discs or {}) do
				if disc.id == disc_id then
					return release, medium
				end
			end
		end
	end
	for _, release in ipairs(releases) do
		for _, medium in ipairs(release.media or {}) do
			if (medium["track-count"] or #(medium.tracks or {})) == tracks then
				return release, medium
			end
		end
	end
end

-- What MusicBrainz says about the disc, as lumen.set_disc_info takes it, and its release; nil and why when nothing.
local function lookup(disc)
	local url = ("%s/discid/%s?toc=%s&inc=artist-credits+recordings+release-groups&fmt=json"):format(
		sources.musicbrainz, disc.disc_id, disc.toc)
	local response, err = get(url)
	if not response then
		return nil, err
	elseif response.status == 404 then
		return nil, "not in MusicBrainz"
	elseif response.status ~= 200 then
		return nil, "MusicBrainz said " .. response.status
	end
	local data, why = json.decode(response.body)
	if type(data) ~= "table" then
		return nil, "MusicBrainz's answer didn't read: " .. tostring(why)
	end
	-- A CD stub: a disc someone entered without a release, its title, artist and tracks alone.
	if not data.releases and data.title then
		local info = { album = data.title, artist = data.artist or "", tracks = {} }
		for i, track in ipairs(data.tracks or {}) do
			info.tracks[i] = track.title or ""
		end
		return info
	end
	local release, medium = choose(data.releases or {}, disc.disc_id, disc.tracks)
	if not release then
		return nil, "no release in MusicBrainz matches it"
	end
	local info = {
		album = release.title or "",
		artist = artist_of(release["artist-credit"]),
		year = (release.date or ""):sub(1, 4),
		release = release.id or "",
		tracks = {},
	}
	for i, track in ipairs(medium.tracks or {}) do
		info.tracks[i] = track.title or (track.recording and track.recording.title) or ""
	end
	return info, release
end

local function has_cover(disc_id)
	for _, ext in ipairs({ ".jpg", ".png" }) do
		local f = io.open(lumen.join(covers_dir, "cd-" .. disc_id .. ext), "rb")
		if f then
			f:close()
			return true
		end
	end
	return false
end

-- The release's front cover, or its release group's when it has none of its own, into covers\cd-<disc ID>: true, or
-- false and why.
local function fetch_cover(disc_id, release)
	if not lumen.mkdir(covers_dir) then
		return false, "no covers folder"
	end
	local art = release["cover-art-archive"] or {}
	local group = release["release-group"] or {}
	local url
	if art.front then
		url = ("%s/release/%s/front-500"):format(sources.coverart, release.id)
	elseif group.id then
		url = ("%s/release-group/%s/front-500"):format(sources.coverart, group.id)
	else
		return false, "no cover"
	end
	local download = lumen.join(covers_dir, "cd-" .. disc_id .. ".download")
	local response, err = get(url, { to = download, timeout_ms = 30000 })
	if not response then
		return false, err
	elseif response.status ~= 200 then
		return false, response.status == 404 and "no cover" or "status " .. response.status
	end
	local f = io.open(download, "rb")
	local head = f and f:read(8) or ""
	if f then
		f:close()
	end
	local ext = head:sub(1, 3) == "\255\216\255" and ".jpg" or head == "\137PNG\r\n\26\n" and ".png"
	if not ext then
		os.remove(download)
		return false, "not an image"
	end
	local final = lumen.join(covers_dir, "cd-" .. disc_id .. ext)
	os.remove(final)
	local ok, why = os.rename(download, final)
	if not ok then
		os.remove(download)
		return false, why
	end
	return true
end

local function check()
	local disc = lumen.disc()
	if not disc or disc.kind ~= "audio" or asked[disc.disc_id] or lumen.setting("online") ~= "yes" then
		return
	end
	-- Known already, cover and all.
	if disc.album and has_cover(disc.disc_id) then
		return
	end
	asked[disc.disc_id] = true
	lumen.spawn(function()
		local info, release = lookup(disc)
		if not info then
			lumen.log(disc.disc_id, release)
			-- No answer, rather than an answer of nothing: asked again the next time it goes in.
			if release ~= "not in MusicBrainz" and release ~= "no release in MusicBrainz matches it" then
				asked[disc.disc_id] = nil
			end
			return
		end
		if not disc.album then
			lumen.set_disc_info(disc.disc_id, info)
			lumen.log(disc.disc_id, "is", info.album, "by", info.artist)
			lumen.notify(("%s by %s"):format(info.album, info.artist))
		end
		if type(release) == "table" and not has_cover(disc.disc_id) then
			local ok, why = fetch_cover(disc.disc_id, release)
			lumen.log(disc.disc_id, ok and "cover fetched" or ("no cover: " .. tostring(why)))
			if ok then
				lumen.art_changed()
			end
		end
	end)
end

lumen.about({ description = "A music CD's album, artist, track titles and cover, from MusicBrainz and the Cover Art Archive", version = lumen.version, author = "Lumen" })

lumen.on("disc", check)
