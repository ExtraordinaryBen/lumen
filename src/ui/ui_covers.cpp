#include "ui_covers.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <sys/stat.h>

#include "sqlite3.h"
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "stb_dxt.h"
#include "ui_system.h"

extern "C" {
#include "lm_platform.h"
}

namespace lumen {

namespace {

// The tables' version, in SQLite's user_version: another one is dropped and made again, as it's only a cache.
constexpr int SCHEMA = 1;
constexpr char PATH_PREFIX[] = "lumen:cover/";

double ms_since(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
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

} // namespace

CoverCache::~CoverCache()
{
	Close();
}

bool CoverCache::Open(const std::string& db_path, const std::string& base_path)
{
	base = base_path;
	// Twice at most: a database that can't be read is removed and made again.
	for (int attempt = 0; attempt < 2 && !db; attempt++) {
		if (sqlite3_open_v2(db_path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK) {
			sqlite3_stmt* version = nullptr;
			int found = -1;
			if (sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &version, nullptr) == SQLITE_OK &&
				sqlite3_step(version) == SQLITE_ROW)
				found = sqlite3_column_int(version, 0);
			sqlite3_finalize(version);
			const std::string create = (found == SCHEMA ? std::string() : "DROP TABLE IF EXISTS covers;") +
				"CREATE TABLE IF NOT EXISTS covers(id INTEGER PRIMARY KEY, source TEXT UNIQUE NOT NULL, size INTEGER NOT NULL,"
				" mtime INTEGER NOT NULL, width INTEGER NOT NULL, height INTEGER NOT NULL, data BLOB NOT NULL);"
				"PRAGMA user_version = " + std::to_string(SCHEMA) + ";";
			if (found >= 0 && sqlite3_exec(db, create.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK)
				break;
		}
		lm_log("ui: %s: %s; made again", db_path.c_str(), db ? sqlite3_errmsg(db) : "can't open it");
		sqlite3_close(db);
		db = nullptr;
		remove(db_path.c_str());
	}
	if (!db) {
		lm_log("ui: no cover cache, so covers are decoded as they're shown");
		return false;
	}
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
	sqlite3_close(db);
	db = nullptr;
	entries.clear();
	lookups.clear();
	jobs.clear();
	done.clear();
	stopping = false;
}

std::string CoverCache::FileOf(const std::string& source) const
{
	return ui_path_absolute(source) ? source : base + source;
}

void CoverCache::Queue(Job job)
{
	{
		std::lock_guard<std::mutex> guard(lock);
		jobs.push_front(std::move(job));
	}
	wake.notify_one();
}

CoverCache::State CoverCache::Find(const std::vector<std::string>& sources, std::string& path, std::string& file)
{
	if (!db || sources.empty())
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
	auto entry = entries.find(file);
	if (entry == entries.end())
		return State::Failed;
	if (entry->second.state == State::Ready)
		path = PATH_PREFIX + std::to_string(entry->second.id);
	return entry->second.state;
}

void CoverCache::Forget()
{
	lookups.clear();
	for (auto entry = entries.begin(); entry != entries.end();)
		entry = entry->second.state == State::Pending ? std::next(entry) : entries.erase(entry);
}

// A lookup's file found, on the caller's thread: ready when covers.db has it, made from the file as it is now, else
// made on the thread.
void CoverCache::Found(const Job& job)
{
	auto known = entries.find(job.source);
	if (known != entries.end())
		return;
	sqlite3_stmt* select = nullptr;
	int64_t id = 0;
	if (sqlite3_prepare_v2(db, "SELECT id FROM covers WHERE source = ? AND size = ? AND mtime = ?", -1, &select, nullptr) ==
		SQLITE_OK) {
		sqlite3_bind_text(select, 1, job.source.c_str(), -1, SQLITE_STATIC);
		sqlite3_bind_int64(select, 2, job.size);
		sqlite3_bind_int64(select, 3, job.mtime);
		if (sqlite3_step(select) == SQLITE_ROW)
			id = sqlite3_column_int64(select, 0);
	}
	sqlite3_finalize(select);
	if (id) {
		entries[job.source] = { State::Ready, id };
		return;
	}
	entries[job.source] = { State::Pending, 0 };
	Job make;
	make.source = job.source;
	make.file = job.file;
	make.size = job.size;
	make.mtime = job.mtime;
	Queue(std::move(make));
}

void CoverCache::Work()
{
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
		result.lookup = !result.job.key.empty();
		if (result.lookup)
			Look(result.job);
		else
			Make(result);
		std::lock_guard<std::mutex> guard(lock);
		done.push_back(std::move(result));
	}
}

// On the thread (base is set before it starts): the first of the job's sources that's a file, as its source, with its
// size and time.
void CoverCache::Look(Job& job) const
{
	for (const std::string& source : job.sources) {
		const std::string file = FileOf(source);
		struct stat info;
		if (stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode)) {
			job.source = source;
			job.file = file;
			job.size = (int64_t)info.st_size;
			job.mtime = (int64_t)info.st_mtime;
			return;
		}
	}
	job.file.clear();
}

// On the thread: the file read, decoded, resized and compressed, each timed, into done.blocks or done.error.
void CoverCache::Make(Done& done)
{
	auto start = std::chrono::steady_clock::now();
	std::vector<unsigned char> data;
	if (FILE* file = fopen(done.job.file.c_str(), "rb")) {
		data.resize((size_t)std::max<int64_t>(done.job.size, 0));
		data.resize(fread(data.data(), 1, data.size(), file));
		fclose(file);
	}
	done.read_ms = ms_since(start);
	if (data.empty()) {
		done.error = "can't read it";
		return;
	}
	start = std::chrono::steady_clock::now();
	std::vector<Rml::byte> rgba;
	Rml::Vector2i size;
	if (!ui_decode_rgba(data.data(), data.size(), rgba, size, done.error))
		return;
	done.decode_ms = ms_since(start);
	done.source_width = size.x;
	done.source_height = size.y;
	start = std::chrono::steady_clock::now();
	const std::vector<unsigned char> fitted = resize(rgba, size.x, size.y, WIDTH, HEIGHT);
	done.resize_ms = ms_since(start);
	start = std::chrono::steady_clock::now();
	done.blocks.resize((size_t)WIDTH * HEIGHT / 2);
	unsigned char block[64];
	for (int by = 0; by < HEIGHT / 4; by++) {
		for (int bx = 0; bx < WIDTH / 4; bx++) {
			for (int y = 0; y < 4; y++)
				memcpy(block + y * 16, &fitted[(((size_t)by * 4 + y) * WIDTH + bx * 4) * 4], 16);
			stb_compress_dxt_block(&done.blocks[((size_t)by * (WIDTH / 4) + bx) * 8], block, 0, STB_DXT_NORMAL);
		}
	}
	done.compress_ms = ms_since(start);
}

bool CoverCache::Store(const Done& result, int64_t& id)
{
	sqlite3_stmt* upsert = nullptr;
	bool ok = sqlite3_prepare_v2(db,
				  "INSERT INTO covers(source, size, mtime, width, height, data) VALUES(?, ?, ?, ?, ?, ?)"
				  " ON CONFLICT(source) DO UPDATE SET size = excluded.size, mtime = excluded.mtime,"
				  " width = excluded.width, height = excluded.height, data = excluded.data",
				  -1, &upsert, nullptr) == SQLITE_OK;
	if (ok) {
		sqlite3_bind_text(upsert, 1, result.job.source.c_str(), -1, SQLITE_STATIC);
		sqlite3_bind_int64(upsert, 2, result.job.size);
		sqlite3_bind_int64(upsert, 3, result.job.mtime);
		sqlite3_bind_int(upsert, 4, WIDTH);
		sqlite3_bind_int(upsert, 5, HEIGHT);
		sqlite3_bind_blob(upsert, 6, result.blocks.data(), (int)result.blocks.size(), SQLITE_STATIC);
		ok = sqlite3_step(upsert) == SQLITE_DONE;
	}
	sqlite3_finalize(upsert);
	sqlite3_stmt* select = nullptr;
	id = 0;
	if (ok && sqlite3_prepare_v2(db, "SELECT id FROM covers WHERE source = ?", -1, &select, nullptr) == SQLITE_OK) {
		sqlite3_bind_text(select, 1, result.job.source.c_str(), -1, SQLITE_STATIC);
		if (sqlite3_step(select) == SQLITE_ROW)
			id = sqlite3_column_int64(select, 0);
	}
	sqlite3_finalize(select);
	return id != 0;
}

bool CoverCache::Pump()
{
	std::vector<Done> finished;
	{
		std::lock_guard<std::mutex> guard(lock);
		finished.swap(done);
	}
	if (finished.empty())
		return false;
	// One transaction for all of them, as each commit waits for the disk.
	sqlite3_exec(db, "BEGIN", nullptr, nullptr, nullptr);
	for (const Done& result : finished) {
		if (result.lookup) {
			// Forgotten meanwhile: looked for again by the next Find.
			auto lookup = lookups.find(result.job.key);
			if (lookup == lookups.end() || lookup->second.done)
				continue;
			lookup->second.done = true;
			lookup->second.source = result.job.source;
			if (!result.job.source.empty())
				Found(result.job);
			continue;
		}
		Entry& entry = entries[result.job.source];
		int64_t id = 0;
		if (!result.error.empty()) {
			lm_log("ui: cover %s: %s", result.job.source.c_str(), result.error.c_str());
			entry = { State::Failed, 0 };
		} else if (!Store(result, id)) {
			lm_log("ui: cover %s: can't store it: %s", result.job.source.c_str(), sqlite3_errmsg(db));
			entry = { State::Failed, 0 };
		} else {
			lm_log("ui: cover %s: made from %dx%d in %.1f ms (read %.1f, decode %.1f, resize %.1f, compress %.1f)",
				result.job.source.c_str(), result.source_width, result.source_height,
				result.read_ms + result.decode_ms + result.resize_ms + result.compress_ms, result.read_ms, result.decode_ms,
				result.resize_ms, result.compress_ms);
			entry = { State::Ready, id };
		}
	}
	sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
	return true;
}

bool CoverCache::Read(const std::string& path, std::vector<unsigned char>& data)
{
	if (!db || path.compare(0, sizeof PATH_PREFIX - 1, PATH_PREFIX) != 0)
		return false;
	const int64_t id = strtoll(path.c_str() + sizeof PATH_PREFIX - 1, nullptr, 10);
	sqlite3_stmt* select = nullptr;
	bool found = false;
	if (sqlite3_prepare_v2(db, "SELECT width, height, data FROM covers WHERE id = ?", -1, &select, nullptr) == SQLITE_OK) {
		sqlite3_bind_int64(select, 1, id);
		if (sqlite3_step(select) == SQLITE_ROW) {
			const int width = sqlite3_column_int(select, 0), height = sqlite3_column_int(select, 1);
			const int bytes = sqlite3_column_bytes(select, 2);
			if (bytes == width * height / 2) {
				data.resize(UI_DXT1_HEADER + (size_t)bytes);
				ui_dxt1_header(data.data(), width, height);
				memcpy(data.data() + UI_DXT1_HEADER, sqlite3_column_blob(select, 2), (size_t)bytes);
				found = true;
			}
		}
	}
	sqlite3_finalize(select);
	return found;
}

} // namespace lumen
