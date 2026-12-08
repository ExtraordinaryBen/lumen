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
	// Opens or makes db_path; base is what relative sources are under. False (logged) when it can't: then every Find
	// fails, and covers are loaded from their files as they are.
	bool Open(const std::string& db_path, const std::string& base);
	void Close();
	// The cover from the first of sources that's there, each an image file as RmlUi's file interface names it. The
	// looking is done on the thread too, as each look for a file on a USB drive takes a while. Ready: path is the
	// texture's, "lumen:cover/<n>", and file the source it's from. Pending: it's being looked for, or made from file;
	// Pump says when it's done. Failed: none of them is there, or the one that is can't be made (logged).
	State Find(const std::vector<std::string>& sources, std::string& path, std::string& file);
	// Every lookup forgotten, and every cover not being made, so the next Find looks again: for files that may have
	// come or changed since.
	void Forget();
	// Stores what the thread has found and made since the last call; true when any lookup or cover finished.
	bool Pump();
	// The bytes of a "lumen:cover/<n>" texture, as UI_DXT1_MAGIC's container (ui_system.h); false when it isn't one.
	bool Read(const std::string& path, std::vector<unsigned char>& data);

private:
	// A lookup (key and sources set: the first of sources that's there becomes source), or a cover to make from source.
	struct Job {
		std::string key;
		std::vector<std::string> sources;
		std::string source;
		std::string file;
		int64_t size = 0;
		int64_t mtime = 0;
	};
	struct Done {
		Job job;
		bool lookup = false;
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
	// A lookup's result: once done, the source found, empty for none.
	struct Lookup {
		bool done = false;
		std::string source;
	};

	void Work();
	void Look(Job& job) const;
	static void Make(Done& done);
	bool Store(const Done& done, int64_t& id);
	void Found(const Job& job);
	void Queue(Job job);
	std::string FileOf(const std::string& source) const;

	sqlite3* db = nullptr;
	std::string base;
	// By source.
	std::unordered_map<std::string, Entry> entries;
	// By the sources looked through, one per line.
	std::unordered_map<std::string, Lookup> lookups;
	std::thread worker;
	std::mutex lock;
	std::condition_variable wake;
	// The newest first: covers asked for last are those near the selection.
	std::deque<Job> jobs;
	std::vector<Done> done;
	bool stopping = false;
};

} // namespace lumen
