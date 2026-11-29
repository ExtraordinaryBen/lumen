#pragma once
// The cover cache: each cover image, as found in a game's folder or covers/, made once into a 256x352 DXT1 texture
// and kept in covers.db beside lumen.xex, so showing it is a read of 45 KB and an upload, with nothing to decode. A
// thread of its own reads, decodes, resizes and compresses; SQLite is built for one thread, so only the caller's
// touches the database. covers.db only holds what can be made again: deleting it is safe.

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct sqlite3;

namespace lumen {

class CoverCache {
public:
	static constexpr int WIDTH = 256;
	static constexpr int HEIGHT = 352;

	enum class State { Ready, Pending, Failed };

	~CoverCache();
	// Opens or makes db_path; base is what relative sources are under. False (logged) when it can't: then every Get
	// fails, and covers are loaded from their files as they are.
	bool Open(const std::string& db_path, const std::string& base);
	void Close();
	// The cover for source, an image file as RmlUi's file interface names it. Ready: path is the texture's,
	// "lumen:cover/<n>". Pending: it's being made; Pump says when it's done. Failed: it can't be, so load source itself.
	State Get(const std::string& source, std::string& path);
	// Stores what the thread has made since the last call; true when any cover became ready or failed.
	bool Pump();
	// The bytes of a "lumen:cover/<n>" texture, as UI_DXT1_MAGIC's container (ui_system.h); false when it isn't one.
	bool Read(const std::string& path, std::vector<unsigned char>& data);

private:
	struct Job {
		std::string source;
		std::string file;
		int64_t size = 0;
		int64_t mtime = 0;
	};
	struct Done {
		Job job;
		std::vector<unsigned char> blocks;
		std::string error;
		// Milliseconds reading, decoding, resizing and compressing.
		double read_ms = 0, decode_ms = 0, resize_ms = 0, compress_ms = 0;
		int source_width = 0, source_height = 0;
	};
	struct Entry {
		State state = State::Pending;
		int64_t id = 0;
	};

	void Work();
	static void Make(Done& done);
	bool Store(const Done& done, int64_t& id);

	sqlite3* db = nullptr;
	std::string base;
	std::unordered_map<std::string, Entry> entries;
	std::thread worker;
	std::mutex lock;
	std::condition_variable wake;
	// The newest first: covers asked for last are those near the selection.
	std::deque<Job> jobs;
	std::vector<Done> done;
	bool stopping = false;
};

} // namespace lumen
