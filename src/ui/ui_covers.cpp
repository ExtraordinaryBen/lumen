#include "ui_covers.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <dirent.h>
#include <sys/stat.h>

#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "stb_dxt.h"
#include "ui_system.h"

extern "C" {
#include "lm_platform.h"
}

namespace lumen {

namespace {

// A cached texture's file: CACHE_MAGIC, CACHE_VERSION, the image's size and date (64-bit), its path's length (32-bit)
// and path, all little-endian, then the texture as UI_DXT1_MAGIC's container. Another version is made again.
constexpr char CACHE_MAGIC[4] = { 'L', 'M', 'C', 'C' };
constexpr uint32_t CACHE_VERSION = 1;
constexpr char CACHE_EXT[] = ".lmc";

double ms_since(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void put(std::vector<unsigned char>& out, uint64_t value, int bytes)
{
	for (int i = 0; i < bytes; i++)
		out.push_back((unsigned char)(value >> (8 * i)));
}

uint64_t get(const unsigned char* in, int bytes)
{
	uint64_t value = 0;
	for (int i = 0; i < bytes; i++)
		value |= (uint64_t)in[i] << (8 * i);
	return value;
}

// A texture's name: its source's FNV-1a hash, as a file's name can't hold every character a path can.
std::string name_of(const std::string& source)
{
	uint64_t hash = 0xCBF29CE484222325ull;
	for (unsigned char c : source)
		hash = (hash ^ c) * 0x100000001B3ull;
	char text[17];
	snprintf(text, sizeof text, "%016llX", (unsigned long long)hash);
	return text;
}

std::vector<unsigned char> read_file(const std::string& path)
{
	std::vector<unsigned char> data;
	if (FILE* file = fopen(path.c_str(), "rb")) {
		unsigned char chunk[16384];
		size_t got;
		while ((got = fread(chunk, 1, sizeof chunk, file)) > 0)
			data.insert(data.end(), chunk, chunk + got);
		fclose(file);
	}
	return data;
}

// A cache file's source, size and date, and where its texture starts; false when it isn't one of this version's.
bool parse_cached(const std::vector<unsigned char>& data, std::string& source, int64_t& size, int64_t& mtime, size_t& start)
{
	if (data.size() < 28 || memcmp(data.data(), CACHE_MAGIC, sizeof CACHE_MAGIC) != 0 || get(&data[4], 4) != CACHE_VERSION)
		return false;
	size = (int64_t)get(&data[8], 8);
	mtime = (int64_t)get(&data[16], 8);
	const size_t length = (size_t)get(&data[24], 4);
	if (data.size() < 28 + length + UI_DXT1_HEADER)
		return false;
	source.assign((const char*)&data[28], length);
	start = 28 + length;
	const unsigned char* texture = &data[start];
	const bool dxt1 = memcmp(texture, UI_DXT1_MAGIC, sizeof UI_DXT1_MAGIC) == 0;
	if (!dxt1 && memcmp(texture, UI_RGBA_MAGIC, sizeof UI_RGBA_MAGIC) != 0)
		return false;
	const uint64_t width = get(texture + 4, 4), height = get(texture + 8, 4);
	return width && height && width <= 4096 && height <= 4096 &&
		data.size() - start - UI_DXT1_HEADER == (dxt1 ? width * height / 2 : width * height * 4);
}

// RGBA resized to width by height, each pixel the average of those it covers in the source, over black where the
// source is transparent, as DXT1 here keeps no alpha.
std::vector<unsigned char> resize(const std::vector<Rml::byte>& rgba, int source_width, int source_height, int width, int height)
{
	std::vector<unsigned char> out((size_t)width * height * 4);
	for (int y = 0; y < height; y++) {
		const int y0 = (int)((int64_t)y * source_height / height);
		const int y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * source_height / height));
		for (int x = 0; x < width; x++) {
			const int x0 = (int)((int64_t)x * source_width / width);
			const int x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * source_width / width));
			uint32_t sum[3] = { 0, 0, 0 };
			for (int sy = y0; sy < y1; sy++) {
				const Rml::byte* p = &rgba[((size_t)sy * source_width + x0) * 4];
				for (int sx = x0; sx < x1; sx++, p += 4)
					for (int c = 0; c < 3; c++)
						sum[c] += (uint32_t)p[c] * p[3] / 255;
			}
			const uint32_t count = (uint32_t)((y1 - y0) * (x1 - x0));
			unsigned char* o = &out[((size_t)y * width + x) * 4];
			for (int c = 0; c < 3; c++)
				o[c] = (unsigned char)((sum[c] + count / 2) / count);
			o[3] = 255;
		}
	}
	return out;
}

// RGBA resized to width by height, each pixel the average of those it covers in the source, premultiplied, its
// transparency kept.
std::vector<unsigned char> resize_premultiplied(const std::vector<Rml::byte>& rgba, int source_width, int source_height,
	int width, int height)
{
	std::vector<unsigned char> out((size_t)width * height * 4);
	for (int y = 0; y < height; y++) {
		const int y0 = (int)((int64_t)y * source_height / height);
		const int y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * source_height / height));
		for (int x = 0; x < width; x++) {
			const int x0 = (int)((int64_t)x * source_width / width);
			const int x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * source_width / width));
			uint32_t sum[4] = { 0, 0, 0, 0 };
			for (int sy = y0; sy < y1; sy++) {
				const Rml::byte* p = &rgba[((size_t)sy * source_width + x0) * 4];
				for (int sx = x0; sx < x1; sx++, p += 4) {
					for (int c = 0; c < 3; c++)
						sum[c] += (uint32_t)p[c] * p[3] / 255;
					sum[3] += p[3];
				}
			}
			const uint32_t count = (uint32_t)((y1 - y0) * (x1 - x0));
			unsigned char* o = &out[((size_t)y * width + x) * 4];
			for (int c = 0; c < 4; c++)
				o[c] = (unsigned char)((sum[c] + count / 2) / count);
		}
	}
	return out;
}

bool is_folder(const std::string& path)
{
	struct stat info;
	return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

} // namespace

CoverCache::CoverCache(int width_, int height_, Shape shape_, std::string prefix_)
	: width(width_), height(height_), shape(shape_), prefix(std::move(prefix_))
{
}

CoverCache::~CoverCache()
{
	Close();
}

bool CoverCache::Open(const std::string& folder_path, const std::string& base_path, const std::string& old_path)
{
	folder = folder_path;
	base = base_path;
	old = old_path;
	// Each folder down to it, as cache/ may not be there either.
	const std::string made = folder.substr(0, folder.size() - 1);
	if (!is_folder(made))
		for (size_t at = base.size(); (at = folder.find_first_of("/\\", at)) != std::string::npos; at++)
			mkdir(folder.substr(0, at).c_str(), 0755);
	if (!is_folder(made)) {
		lm_log("ui: %s can't be made, so covers are decoded as they're shown", folder.c_str());
		return false;
	}
	open = true;
	worker = std::thread([this] { Work(); });
	return true;
}

void CoverCache::Close()
{
	if (worker.joinable()) {
		{
			std::lock_guard<std::mutex> guard(lock);
			stopping = true;
		}
		wake.notify_all();
		worker.join();
	}
	open = false;
	entries.clear();
	names.clear();
	lookups.clear();
	jobs.clear();
	done.clear();
	stopping = false;
	outstanding = 0;
	pruned = false;
}

std::string CoverCache::FileOf(const std::string& source) const
{
	return ui_path_absolute(source) ? source : base + source;
}

std::string CoverCache::CacheFile(const std::string& source) const
{
	return folder + name_of(source) + CACHE_EXT;
}

void CoverCache::Queue(Job job)
{
	{
		std::lock_guard<std::mutex> guard(lock);
		if (job.kind == Kind::Prune)
			jobs.push_back(std::move(job));
		else
			jobs.push_front(std::move(job));
	}
	outstanding++;
	wake.notify_one();
}

CoverCache::State CoverCache::Find(const std::vector<std::string>& sources, std::string& path, std::string& file)
{
	if (!open || sources.empty())
		return State::Failed;
	std::string key;
	for (const std::string& source : sources)
		key += source + "\n";
	auto known = lookups.find(key);
	if (known == lookups.end()) {
		lookups[key] = Lookup();
		Job job;
		job.key = key;
		job.sources = sources;
		Queue(std::move(job));
		return State::Pending;
	}
	if (!known->second.done)
		return State::Pending;
	if (known->second.source.empty())
		return State::Failed;
	file = known->second.source;
	auto found = entries.find(file);
	if (found == entries.end())
		return State::Failed;
	Entry& entry = found->second;
	// Let go to keep memory down: read again on the thread.
	if (entry.state == State::Ready && entry.texture.empty()) {
		entry.state = State::Pending;
		Job job;
		job.kind = Kind::Load;
		job.source = file;
		job.file = entry.file;
		job.size = entry.size;
		job.mtime = entry.mtime;
		Queue(std::move(job));
	}
	if (entry.state == State::Ready) {
		path = prefix + name_of(file);
		entry.used = ++uses;
	}
	return entry.state;
}

void CoverCache::Forget()
{
	lookups.clear();
	for (auto entry = entries.begin(); entry != entries.end();)
		entry = entry->second.state == State::Failed ? entries.erase(entry) : std::next(entry);
}

void CoverCache::Work()
{
	// An older Lumen's covers, all of which this one makes again.
	struct stat info;
	if (!old.empty() && stat(old.c_str(), &info) == 0 && remove(old.c_str()) == 0)
		lm_log("ui: %s, an older Lumen's cover cache, removed", old.c_str());
	for (;;) {
		Done result;
		{
			std::unique_lock<std::mutex> guard(lock);
			wake.wait(guard, [this] { return stopping || !jobs.empty(); });
			if (stopping)
				return;
			result.job = std::move(jobs.front());
			jobs.pop_front();
		}
		switch (result.job.kind) {
		case Kind::Lookup:
			Look(result);
			break;
		case Kind::Load:
			if (!ReadCached(result.job, result.texture))
				Make(result);
			break;
		case Kind::Make:
			Make(result);
			break;
		case Kind::Prune:
			Prune(result);
			break;
		}
		std::lock_guard<std::mutex> guard(lock);
		done.push_back(std::move(result));
	}
}

// On the thread: the cache's texture for job's source, when it's there and made from the image as it is now.
bool CoverCache::ReadCached(const Job& job, std::vector<unsigned char>& texture) const
{
	const std::vector<unsigned char> data = read_file(CacheFile(job.source));
	std::string source;
	int64_t size = 0, mtime = 0;
	size_t start = 0;
	if (!parse_cached(data, source, size, mtime, start) || source != job.source || size != job.size || mtime != job.mtime)
		return false;
	texture.assign(data.begin() + (ptrdiff_t)start, data.end());
	return true;
}

// On the thread (base is set before it starts): the first of the job's sources that's a file, as its source, with its
// size and time, and its texture when the cache has it.
void CoverCache::Look(Done& result) const
{
	Job& job = result.job;
	for (const std::string& source : job.sources) {
		const std::string file = FileOf(source);
		struct stat info;
		if (stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode)) {
			job.source = source;
			job.file = file;
			job.size = (int64_t)info.st_size;
			job.mtime = (int64_t)info.st_mtime;
			ReadCached(job, result.texture);
			return;
		}
	}
	job.file.clear();
}

// On the thread: the image read, decoded, resized and compressed, each timed, into done.texture or done.error, and
// written to the cache (written as a part, then renamed, so a cache file is never half of one).
void CoverCache::Make(Done& result) const
{
	result.made = true;
	result.texture.clear();
	auto start = std::chrono::steady_clock::now();
	const std::vector<unsigned char> data = read_file(result.job.file);
	result.read_ms = ms_since(start);
	if (data.empty()) {
		result.error = "can't read it";
		return;
	}
	start = std::chrono::steady_clock::now();
	std::vector<Rml::byte> rgba;
	Rml::Vector2i size;
	if (!ui_decode_rgba(data.data(), data.size(), rgba, size, result.error))
		return;
	result.decode_ms = ms_since(start);
	result.source_width = size.x;
	result.source_height = size.y;
	start = std::chrono::steady_clock::now();
	std::vector<unsigned char>& texture = result.texture;
	if (shape == Shape::Fit) {
		// Within width by height, its shape kept, never bigger than it is.
		const double scale = std::min({ 1.0, (double)width / size.x, (double)height / size.y });
		const int w = std::max(1, (int)(size.x * scale + 0.5)), h = std::max(1, (int)(size.y * scale + 0.5));
		const std::vector<unsigned char> fitted = resize_premultiplied(rgba, size.x, size.y, w, h);
		result.resize_ms = ms_since(start);
		texture.resize(UI_RGBA_HEADER + fitted.size());
		ui_rgba_header(texture.data(), w, h);
		memcpy(texture.data() + UI_RGBA_HEADER, fitted.data(), fitted.size());
	} else {
		const std::vector<unsigned char> fitted = resize(rgba, size.x, size.y, width, height);
		result.resize_ms = ms_since(start);
		start = std::chrono::steady_clock::now();
		texture.resize(UI_DXT1_HEADER + (size_t)width * height / 2);
		ui_dxt1_header(texture.data(), width, height);
		unsigned char block[64];
		for (int by = 0; by < height / 4; by++) {
			for (int bx = 0; bx < width / 4; bx++) {
				for (int y = 0; y < 4; y++)
					memcpy(block + y * 16, &fitted[(((size_t)by * 4 + y) * width + bx * 4) * 4], 16);
				stb_compress_dxt_block(&texture[UI_DXT1_HEADER + ((size_t)by * (width / 4) + bx) * 8], block, 0,
					STB_DXT_NORMAL);
			}
		}
		result.compress_ms = ms_since(start);
	}
	start = std::chrono::steady_clock::now();
	std::vector<unsigned char> out(CACHE_MAGIC, CACHE_MAGIC + sizeof CACHE_MAGIC);
	put(out, CACHE_VERSION, 4);
	put(out, (uint64_t)result.job.size, 8);
	put(out, (uint64_t)result.job.mtime, 8);
	put(out, result.job.source.size(), 4);
	out.insert(out.end(), result.job.source.begin(), result.job.source.end());
	out.insert(out.end(), texture.begin(), texture.end());
	const std::string path = CacheFile(result.job.source), part = path + ".part";
	bool written = false;
	if (FILE* file = fopen(part.c_str(), "wb")) {
		written = fwrite(out.data(), 1, out.size(), file) == out.size();
		written = fclose(file) == 0 && written;
	}
	if (!written || rename(part.c_str(), path.c_str()) != 0) {
		remove(part.c_str());
		lm_log("ui: cover %s: can't keep it in %s", result.job.source.c_str(), folder.c_str());
	}
	result.write_ms = ms_since(start);
}

// On the thread: the cache's textures whose images are gone from a folder that's still there, removed. One whose
// folder isn't, such as on a USB drive not plugged in, is kept for when it's back; parts left by a stop are removed.
void CoverCache::Prune(Done& result) const
{
	DIR* dir = opendir(folder.substr(0, folder.size() - 1).c_str());
	if (!dir)
		return;
	std::vector<std::string> gone, damaged;
	while (struct dirent* d = readdir(dir)) {
		const std::string name = d->d_name;
		const std::string path = folder + name;
		if (name.size() > 5 && name.compare(name.size() - 5, 5, ".part") == 0) {
			damaged.push_back(path);
			continue;
		}
		const size_t ext = sizeof CACHE_EXT - 1;
		if (name.size() <= ext || name.compare(name.size() - ext, ext, CACHE_EXT) != 0)
			continue;
		std::string source;
		int64_t size = 0, mtime = 0;
		size_t start = 0;
		if (!parse_cached(read_file(path), source, size, mtime, start)) {
			damaged.push_back(path);
			continue;
		}
		const std::string file = FileOf(source);
		struct stat info;
		if (stat(file.c_str(), &info) == 0)
			continue;
		const size_t slash = file.find_last_of("/\\");
		if (slash != std::string::npos && is_folder(file.substr(0, slash)))
			gone.push_back(path);
	}
	closedir(dir);
	for (const std::string& path : gone)
		if (remove(path.c_str()) == 0)
			result.removed++;
	for (const std::string& path : damaged)
		if (remove(path.c_str()) == 0)
			result.damaged++;
}

// A finished job's texture taken, or its failure logged.
void CoverCache::Took(const Done& result)
{
	Entry& entry = entries[result.job.source];
	if (!result.error.empty()) {
		lm_log("ui: cover %s: %s", result.job.source.c_str(), result.error.c_str());
		entry.state = State::Failed;
		entry.texture.clear();
		return;
	}
	if (result.made)
		lm_log("ui: cover %s: made from %dx%d in %.1f ms (read %.1f, decode %.1f, resize %.1f, compress %.1f, write %.1f)",
			result.job.source.c_str(), result.source_width, result.source_height,
			result.read_ms + result.decode_ms + result.resize_ms + result.compress_ms + result.write_ms, result.read_ms,
			result.decode_ms, result.resize_ms, result.compress_ms, result.write_ms);
	entry.state = State::Ready;
	entry.size = result.job.size;
	entry.mtime = result.job.mtime;
	entry.file = result.job.file;
	entry.texture = result.texture;
	entry.used = ++uses;
	names[name_of(result.job.source)] = result.job.source;
}

bool CoverCache::Pump()
{
	std::vector<Done> finished;
	{
		std::lock_guard<std::mutex> guard(lock);
		finished.swap(done);
	}
	outstanding -= finished.size();
	// The covers asked for so far done: time to look for textures whose images are gone, once.
	if (open && !pruned && outstanding == 0 && !lookups.empty()) {
		pruned = true;
		Job job;
		job.kind = Kind::Prune;
		Queue(std::move(job));
	}
	if (finished.empty())
		return false;
	for (Done& result : finished) {
		switch (result.job.kind) {
		case Kind::Prune:
			if (result.removed)
				lm_log("ui: %s: %zu cover%s whose image is gone removed", folder.c_str(), result.removed,
					result.removed == 1 ? "" : "s");
			if (result.damaged)
				lm_log("ui: %s: %zu damaged cover%s removed", folder.c_str(), result.damaged, result.damaged == 1 ? "" : "s");
			break;
		case Kind::Lookup: {
			// Forgotten meanwhile: looked for again by the next Find.
			auto lookup = lookups.find(result.job.key);
			if (lookup == lookups.end() || lookup->second.done)
				break;
			lookup->second.done = true;
			lookup->second.source = result.job.source;
			if (result.job.source.empty())
				break;
			auto known = entries.find(result.job.source);
			// Being made, or ready from the image as it is: kept.
			if (known != entries.end() && known->second.state != State::Failed && known->second.size == result.job.size &&
				known->second.mtime == result.job.mtime) {
				if (known->second.state == State::Ready && known->second.texture.empty() && !result.texture.empty())
					known->second.texture = std::move(result.texture);
				break;
			}
			if (!result.texture.empty()) {
				Took(result);
				break;
			}
			Entry& entry = entries[result.job.source];
			entry.state = State::Pending;
			entry.size = result.job.size;
			entry.mtime = result.job.mtime;
			entry.texture.clear();
			Job make = result.job;
			make.kind = Kind::Make;
			make.key.clear();
			make.sources.clear();
			Queue(std::move(make));
			break;
		}
		case Kind::Load:
		case Kind::Make:
			Took(result);
			break;
		}
	}
	Trim();
	return true;
}

// Past KEEP textures in memory, the least recently used let go.
void CoverCache::Trim()
{
	std::vector<Entry*> held;
	for (auto& entry : entries)
		if (!entry.second.texture.empty())
			held.push_back(&entry.second);
	if (held.size() <= KEEP)
		return;
	std::sort(held.begin(), held.end(), [](const Entry* a, const Entry* b) { return a->used < b->used; });
	for (size_t i = 0; i < held.size() - KEEP; i++) {
		held[i]->texture.clear();
		held[i]->texture.shrink_to_fit();
	}
}

bool CoverCache::Read(const std::string& path, std::vector<unsigned char>& data)
{
	if (!open || path.compare(0, prefix.size(), prefix) != 0)
		return false;
	auto name = names.find(path.substr(prefix.size()));
	if (name == names.end())
		return false;
	auto entry = entries.find(name->second);
	if (entry == entries.end() || entry->second.state != State::Ready)
		return false;
	entry->second.used = ++uses;
	if (!entry->second.texture.empty()) {
		data = entry->second.texture;
		return true;
	}
	// Let go since it was found (rare: a cover kept waiting past KEEP others): read here.
	Job job;
	job.source = name->second;
	job.size = entry->second.size;
	job.mtime = entry->second.mtime;
	return ReadCached(job, data);
}

} // namespace lumen
