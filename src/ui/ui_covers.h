#pragma once
// The cover cache: each cover image, as found in a game's folder or covers/, made once into a 256x352 DXT1 texture
// and kept as a file of its own in cache/covers/ beside lumen.xex. A second, the picture cache, does the same for the
// pictures beside a page (an album's art, a plugin's images) into cache/pictures/: each fitted into 400x400, its shape
// and transparency kept, as premultiplied RGBA (ui_system.h's UI_RGBA_MAGIC). Each texture's file holds the image's
// path, size and date, so it's made again when the image changes. A thread of its own does all the reading and
// writing: it looks for each image, reads its texture back (45 KB for a cover, with nothing to decode) or makes it
// (reading, decoding, resizing and compressing), and hands it over in memory, so the caller only uploads it. Read on
// the caller's thread, a cover took it 10 to 50 ms on the console while the scan used the drive. The caches only hold
// what can be made again: deleting them is safe. Once the images asked for at start are done, the textures whose
// images are gone are removed.

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace lumen {

class CoverCache {
public:
	// The textures kept in memory, the least recently used let go past it (and read again on the thread if wanted).
	static constexpr size_t KEEP = 96;

	enum class State { Ready, Pending, Failed };
	// How an image becomes a texture: stretched to width by height as DXT1 (covers), or fitted within it, never made
	// bigger, as RGBA (pictures).
	enum class Shape { Stretch, Fit };

	// prefix is what its textures' paths start with ("lumen:cover/").
	CoverCache(int width = 256, int height = 352, Shape shape = Shape::Stretch, std::string prefix = "lumen:cover/");
	~CoverCache();
	// Makes folder (ending in a separator) when it isn't there; base is what relative sources are under, and old a
	// file an older Lumen kept covers in, removed. False (logged) when the folder can't be made: then every Find
	// fails, and covers are loaded from their files as they are.
	bool Open(const std::string& folder, const std::string& base, const std::string& old);
	void Close();
	// The cover from the first of sources that's there, each an image file as RmlUi's file interface names it. Ready:
	// path is the texture's, "lumen:cover/<name>", and file the source it's from. Pending: it's being looked for, read
	// or made on the thread; Pump says when it's done. Failed: none of them is there, or the one that is can't be made
	// (logged).
	State Find(const std::vector<std::string>& sources, std::string& path, std::string& file);
	// Every lookup forgotten, so the next Find looks again: for files that may have come or changed since. Textures
	// whose images haven't changed are kept.
	void Forget();
	// Takes what the thread has found, read and made since the last call; true when any of it finished.
	bool Pump();
	// The bytes of a "<prefix><name>" texture, as UI_DXT1_MAGIC's or UI_RGBA_MAGIC's container (ui_system.h); false
	// when it isn't one.
	bool Read(const std::string& path, std::vector<unsigned char>& data);

private:
	enum class Kind {
		// The first of sources that's there becomes source, with its texture when the cache has it made from it as it is.
		Lookup,
		// source's texture read again, or made when the cache's is gone or out of date.
		Load,
		// source's texture made, and kept.
		Make,
		// The cache's textures whose images are gone removed.
		Prune,
	};
	struct Job {
		Kind kind = Kind::Lookup;
		std::string key;
		std::vector<std::string> sources;
		std::string source;
		std::string file;
		int64_t size = 0;
		int64_t mtime = 0;
	};
	struct Done {
		Job job;
		// UI_DXT1_MAGIC's container; empty when there's none.
		std::vector<unsigned char> texture;
		bool made = false;
		std::string error;
		// A prune's textures removed as their images are gone, and as they couldn't be read (or were half written).
		size_t removed = 0, damaged = 0;
		// Milliseconds reading, decoding, resizing, compressing and writing, for one made.
		double read_ms = 0, decode_ms = 0, resize_ms = 0, compress_ms = 0, write_ms = 0;
		int source_width = 0, source_height = 0;
	};
	struct Entry {
		State state = State::Pending;
		int64_t size = 0;
		int64_t mtime = 0;
		std::string file;
		// Empty while Pending, or once let go.
		std::vector<unsigned char> texture;
		uint64_t used = 0;
	};
	// A lookup's result: once done, the source found, empty for none.
	struct Lookup {
		bool done = false;
		std::string source;
	};

	void Work();
	void Look(Done& done) const;
	void Make(Done& done) const;
	void Prune(Done& done) const;
	bool ReadCached(const Job& job, std::vector<unsigned char>& texture) const;
	void Queue(Job job);
	void Took(const Done& done);
	void Trim();
	std::string FileOf(const std::string& source) const;
	std::string CacheFile(const std::string& source) const;

	const int width;
	const int height;
	const Shape shape;
	const std::string prefix;
	std::string folder;
	std::string base;
	std::string old;
	bool open = false;
	// By source.
	std::unordered_map<std::string, Entry> entries;
	// Each texture's name to its source.
	std::unordered_map<std::string, std::string> names;
	// By the sources looked through, one per line.
	std::unordered_map<std::string, Lookup> lookups;
	uint64_t uses = 0;
	std::thread worker;
	std::mutex lock;
	std::condition_variable wake;
	// The newest first: covers asked for last are those near the selection. A prune goes last.
	std::deque<Job> jobs;
	std::vector<Done> done;
	bool stopping = false;
	// Jobs queued and not yet taken; and whether this run's prune has been queued.
	size_t outstanding = 0;
	bool pruned = false;
};

} // namespace lumen
