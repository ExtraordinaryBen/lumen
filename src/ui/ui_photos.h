#pragma once
// The photo viewer's loader (docs/PHOTOS.md): each picture read, decoded, turned upright by its EXIF orientation and made
// to fit the screen on a thread of its own, and handed over in memory as UI_RGBA_MAGIC's container (ui_system.h), so
// the main thread only gives RmlUi its name. A 12 megapixel JPEG takes seconds to decode on the console, and the cover
// cache's thread is for covers: these are others, two of them (one reads while the other decodes), holding the pictures
// asked for and, within a budget of memory, the ones last looked at, so going back and forth is instant. Nothing is
// written to disk. On the console a picture is handed over as the texture's own texels (UI_ARGB_MAGIC), so the main
// thread only uploads it.

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern "C" {
#include "lm_exif.h"
}

namespace lumen {

struct Photo {
	std::string path;
	// "lumen:photo/<n>" once made: the name RmlUi loads it by.
	std::string name;
	bool ok = false;
	// Why not, when it isn't.
	std::string error;
	// As shown (made smaller to fit, never bigger), and as the picture is, upright.
	int width = 0, height = 0;
	int source_width = 0, source_height = 0;
	uint64_t file_bytes = 0;
	bool has_exif = false;
	lm_exif exif;
	std::vector<unsigned char> container;
	// An animation (a GIF or APNG): the frames after the first, as containers too, every frame's delay in ms (empty for a
	// still) and the names of the frames after the first. container, name and width and height are the first frame's.
	std::vector<std::vector<unsigned char>> more;
	std::vector<int> delays;
	std::vector<std::string> more_names;
	size_t Frames() const { return delays.empty() ? 1 : delays.size(); }
	const std::string& FrameName(size_t frame) const { return frame == 0 ? name : more_names[frame - 1]; }
	uint64_t Bytes() const
	{
		uint64_t total = container.size();
		for (const auto& frame : more)
			total += frame.size();
		return total;
	}
	// The small picture in the file's EXIF, made at once for a picture still being made, rather than the picture.
	bool preview = false;
	// Milliseconds reading, decoding, resizing and turning it, for the log.
	double read_ms = 0, decode_ms = 0, resize_ms = 0, turn_ms = 0;
};

class PhotoLoader {
public:
	// What a picture is made to fit: a little over the screen, for zooming in on later.
	static constexpr int MAX_WIDTH = 1920;
	static constexpr int MAX_HEIGHT = 1080;
	// What it will take: 16384 pixels a side and 40 megapixels (160 MB of pixels while it's decoded), 64 MB of file.
	static constexpr int MAX_SIDE = 16384;
	static constexpr uint64_t MAX_PIXELS = 40000000ull;
	static constexpr uint64_t MAX_FILE = 64ull * 1024 * 1024;
	// An animation's frames as the file holds them (canvas size, 4 bytes a pixel) up to this much, and this many; more are
	// left off the end of it.
	static constexpr uint64_t MAX_ANIMATION = 64ull * 1024 * 1024;
	static constexpr size_t MAX_FRAMES = 400;
	// The pictures made and kept, in bytes: the console has over 400 MB free after it starts. The oldest not wanted go
	// when it's over.
	static constexpr uint64_t BUDGET = 100ull * 1024 * 1024;
	// Threads making them.
	static constexpr int WORKERS = 2;
	// How many of the first wanted get their EXIF preview, which is read before any of them is made.
	static constexpr size_t PREVIEWS = 2;
	// What a picture not made yet is taken to need in Trim, when none is made: a 1920 by 1080 one.
	static constexpr uint64_t GUESS_BYTES = 8ull * 1024 * 1024;

	PhotoLoader();
	~PhotoLoader();
	void Open();
	void Close();
	// The pictures wanted, the most wanted first, as many as the budget holds: the whole folder may be asked for, and the
	// nearest are made until the memory is used, the farthest let go as the nearer are wanted. Those not kept aren't
	// started; a picture being made is finished, and let go when it's done unless it's kept by then.
	void Want(const std::vector<std::string>& paths);
	// Everything let go, made or not: the viewer is left.
	void Forget();
	// Takes what the thread has made since the last call; true when any of it was wanted.
	bool Pump();
	// A picture asked for and finished, or nullptr.
	const Photo* Find(const std::string& path) const;
	// The small picture in its EXIF, a blur of it made in a moment, for while it's made; nullptr when it has none or it
	// isn't made yet. Only the first few wanted get one.
	const Photo* FindPreview(const std::string& path) const;
	// The bytes of a "lumen:photo/<n>" picture; false when it isn't one.
	bool Read(const std::string& name, std::vector<unsigned char>& data) const;

private:
	void Work();
	Photo Make(const std::string& path);
	bool MakeAnimation(Photo& photo, const std::vector<unsigned char>& bytes);
	// The picture in the file's EXIF, from the file's first bytes.
	Photo MakePreview(const std::string& path);
	// Of the wanted, as many as the budget holds are kept and made; the rest let go.
	void Trim();
	// Under lock: the first wanted path nothing has been started for.
	bool NextLocked(std::string& path, bool& preview) const;

	std::vector<std::thread> workers;
	mutable std::mutex lock;
	std::condition_variable wake;
	bool stopping = false;
	bool open = false;
	std::vector<std::string> wanted;
	// Paths started, finished or failed, and the one being made, under lock.
	std::unordered_set<std::string> claimed;
	std::unordered_set<std::string> inflight;
	// The pictures a preview was started for, under lock.
	std::unordered_set<std::string> previewing;
	// One file is read at a time: a USB drive reads two at once slower than one after the other.
	std::mutex reading;
	std::vector<Photo> finished;
	uint64_t next_name = 1;
	// Main thread only: the pictures wanted, in order.
	std::vector<std::string> order;
	// Main thread only.
	std::unordered_map<std::string, Photo> results;
	// A name (any frame's) to its picture's path and which frame.
	std::unordered_map<std::string, std::pair<std::string, size_t>> names;
	std::unordered_map<std::string, Photo> previews;
	std::unordered_map<std::string, std::string> preview_names;
};

} // namespace lumen
