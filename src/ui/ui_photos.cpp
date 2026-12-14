#include "ui_photos.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <strings.h>

#include "ui_system.h"

extern "C" {
#include "lm_platform.h"
}

namespace lumen {

namespace {

double ms_since(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// A picture turned upright for its EXIF orientation (1 to 8), as the camera meant it to be seen: out is the picture's
// pixels (width by height, RGBA) in their new places, and width and height swap for the quarter turns. The orientation
// says how the stored picture is placed against what's upright: 2 is mirrored left to right, 3 upside down, 4 mirrored
// top to bottom, 5 mirrored along the diagonal from top left, 6 a quarter turn clockwise to put upright, 7 mirrored
// along the other diagonal, 8 a quarter turn the other way.
std::vector<unsigned char> turn(const std::vector<unsigned char>& in, int& width, int& height, int orientation)
{
	if (orientation < 2 || orientation > 8)
		return in;
	const int w = width, h = height;
	const bool swap = orientation >= 5;
	const int out_w = swap ? h : w, out_h = swap ? w : h;
	std::vector<unsigned char> out(in.size());
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			int nx = x, ny = y;
			switch (orientation) {
			case 2: nx = w - 1 - x; break;
			case 3: nx = w - 1 - x; ny = h - 1 - y; break;
			case 4: ny = h - 1 - y; break;
			case 5: nx = y; ny = x; break;
			case 6: nx = h - 1 - y; ny = x; break;
			case 7: nx = h - 1 - y; ny = w - 1 - x; break;
			case 8: nx = y; ny = w - 1 - x; break;
			}
			memcpy(&out[((size_t)ny * out_w + nx) * 4], &in[((size_t)y * w + x) * 4], 4);
		}
	}
	width = out_w;
	height = out_h;
	return out;
}

// A picture's pixels (premultiplied RGBA) as the container RmlUi loads it from: on the console, made ready for the
// texture here, on the thread that made it, so the main thread only uploads it.
std::vector<unsigned char> pack(const std::vector<unsigned char>& pixels, int width, int height)
{
	std::vector<unsigned char> out(UI_RGBA_HEADER + pixels.size());
	if (strcmp(lm_platform_name, "xbox360") == 0) {
		ui_argb_header(out.data(), width, height);
		unsigned char* texels = out.data() + UI_RGBA_HEADER;
		for (size_t i = 0; i < pixels.size(); i += 4) {
			const uint32_t texel = (uint32_t)pixels[i + 3] << 24 | (uint32_t)pixels[i] << 16 | (uint32_t)pixels[i + 1] << 8 |
				pixels[i + 2];
			memcpy(texels + i, &texel, 4);
		}
	} else {
		ui_rgba_header(out.data(), width, height);
		memcpy(out.data() + UI_RGBA_HEADER, pixels.data(), pixels.size());
	}
	return out;
}

} // namespace

PhotoLoader::PhotoLoader() = default;

PhotoLoader::~PhotoLoader()
{
	Close();
}

void PhotoLoader::Open()
{
	if (open)
		return;
	open = true;
	stopping = false;
	for (int i = 0; i < WORKERS; i++)
		workers.emplace_back([this] { Work(); });
}

void PhotoLoader::Close()
{
	if (!workers.empty()) {
		{
			std::lock_guard<std::mutex> guard(lock);
			stopping = true;
		}
		wake.notify_all();
		for (std::thread& worker : workers)
			worker.join();
		workers.clear();
	}
	open = false;
	wanted.clear();
	claimed.clear();
	finished.clear();
	results.clear();
	names.clear();
}

bool PhotoLoader::NextLocked(std::string& path, bool& preview) const
{
	// A preview of the first few wanted, as it takes a moment, before anything is made whole.
	for (size_t i = 0; i < wanted.size() && i < PREVIEWS; i++) {
		if (!previewing.count(wanted[i]) && !claimed.count(wanted[i])) {
			path = wanted[i];
			preview = true;
			return true;
		}
	}
	preview = false;
	for (const std::string& candidate : wanted) {
		if (!claimed.count(candidate)) {
			path = candidate;
			return true;
		}
	}
	return false;
}

void PhotoLoader::Want(const std::vector<std::string>& paths)
{
	order = paths;
	Trim();
}

// Of the pictures wanted, in order, as many as fit the budget (those made at their size, the others at the average of
// those made): kept and made; the rest are let go, made or not. So with the whole folder asked for, the nearest are made
// until the memory is used, and as the viewer moves the farthest go as the nearer come.
void PhotoLoader::Trim()
{
	uint64_t known = 0, made = 0;
	for (const auto& entry : results) {
		if (!entry.second.container.empty()) {
			known += entry.second.Bytes();
			made++;
		}
	}
	const uint64_t guess = made ? known / made : GUESS_BYTES;
	std::vector<std::string> keep;
	std::unordered_set<std::string> keeping;
	uint64_t total = 0;
	for (const std::string& path : order) {
		auto have = results.find(path);
		const uint64_t size = have != results.end() ? have->second.Bytes() : guess;
		if (!keep.empty() && total + size > BUDGET)
			break;
		total += size;
		keep.push_back(path);
		keeping.insert(path);
	}
	for (auto it = results.begin(); it != results.end();) {
		if (keeping.count(it->first)) {
			++it;
		} else {
			for (size_t frame = 0; frame < it->second.Frames(); frame++)
				names.erase(it->second.FrameName(frame));
			it = results.erase(it);
		}
	}
	for (auto it = previews.begin(); it != previews.end();) {
		const auto at = std::find(keep.begin(), keep.end(), it->first);
		if (at != keep.end() && (size_t)(at - keep.begin()) < PREVIEWS) {
			++it;
		} else {
			preview_names.erase(it->second.name);
			it = previews.erase(it);
		}
	}
	{
		std::lock_guard<std::mutex> guard(lock);
		wanted = keep;
		for (auto it = previewing.begin(); it != previewing.end();) {
			const auto at = std::find(keep.begin(), keep.end(), *it);
			if (at != keep.end() && (size_t)(at - keep.begin()) < PREVIEWS)
				++it;
			else
				it = previewing.erase(it);
		}
		// Started but not made, and no longer kept: dropped when it's done (Pump). Not claimed, so a later want of a
		// picture let go makes it again.
		for (auto it = claimed.begin(); it != claimed.end();) {
			if (!keeping.count(*it) && !inflight.count(*it) &&
				std::none_of(finished.begin(), finished.end(), [&](const Photo& done) { return done.path == *it; }))
				it = claimed.erase(it);
			else
				++it;
		}
	}
	wake.notify_all();
}

void PhotoLoader::Forget()
{
	order.clear();
	Trim();
	results.clear();
	names.clear();
	previews.clear();
	preview_names.clear();
	std::lock_guard<std::mutex> guard(lock);
	claimed.clear();
	previewing.clear();
}

bool PhotoLoader::Pump()
{
	std::vector<Photo> done;
	{
		std::lock_guard<std::mutex> guard(lock);
		done.swap(finished);
	}
	bool any = false;
	for (Photo& photo : done) {
		if (photo.preview) {
			bool near;
			{
				std::lock_guard<std::mutex> guard(lock);
				const auto at = std::find(wanted.begin(), wanted.end(), photo.path);
				near = at != wanted.end() && (size_t)(at - wanted.begin()) < PREVIEWS;
			}
			if (near && !photo.container.empty() && !results.count(photo.path)) {
				const std::string path = photo.path;
				preview_names[photo.name] = path;
				previews[path] = std::move(photo);
				any = true;
			}
			continue;
		}
		bool wanted_still;
		{
			std::lock_guard<std::mutex> guard(lock);
			wanted_still = std::find(wanted.begin(), wanted.end(), photo.path) != wanted.end();
			if (!wanted_still)
				claimed.erase(photo.path);
		}
		if (!wanted_still)
			continue;
		const std::string path = photo.path;
		for (size_t frame = 0; frame < photo.Frames(); frame++)
			names[photo.FrameName(frame)] = { path, frame };
		results[path] = std::move(photo);
		any = true;
	}
	if (any)
		Trim();
	return any;
}

const Photo* PhotoLoader::Find(const std::string& path) const
{
	auto found = results.find(path);
	return found == results.end() ? nullptr : &found->second;
}

const Photo* PhotoLoader::FindPreview(const std::string& path) const
{
	auto found = previews.find(path);
	return found == previews.end() ? nullptr : &found->second;
}

bool PhotoLoader::Read(const std::string& name, std::vector<unsigned char>& data) const
{
	auto known = names.find(name);
	if (known != names.end()) {
		auto found = results.find(known->second.first);
		if (found == results.end() || found->second.container.empty())
			return false;
		const size_t frame = known->second.second;
		if (frame > found->second.more.size())
			return false;
		data = frame == 0 ? found->second.container : found->second.more[frame - 1];
		return true;
	}
	auto preview = preview_names.find(name);
	if (preview == preview_names.end())
		return false;
	auto found = previews.find(preview->second);
	if (found == previews.end() || found->second.container.empty())
		return false;
	data = found->second.container;
	return true;
}

void PhotoLoader::Work()
{
	for (;;) {
		std::string path;
		bool preview = false;
		{
			std::unique_lock<std::mutex> guard(lock);
			wake.wait(guard, [&] { return stopping || NextLocked(path, preview); });
			if (stopping)
				return;
			if (preview) {
				previewing.insert(path);
			} else {
				claimed.insert(path);
				inflight.insert(path);
			}
		}
		Photo photo = preview ? MakePreview(path) : Make(path);
		std::lock_guard<std::mutex> guard(lock);
		if (!preview)
			inflight.erase(path);
		finished.push_back(std::move(photo));
	}
}

Photo PhotoLoader::MakePreview(const std::string& path)
{
	Photo photo;
	photo.path = path;
	photo.preview = true;
	{
		std::lock_guard<std::mutex> guard(lock);
		photo.name = "lumen:photo/" + std::to_string(next_name++);
	}
	// Only a JPEG has the preview.
	const size_t dot = path.rfind('.');
	if (dot == std::string::npos || (strcasecmp(path.c_str() + dot, ".jpg") != 0 && strcasecmp(path.c_str() + dot, ".jpeg") != 0))
		return photo;
	const auto start = std::chrono::steady_clock::now();
	std::vector<unsigned char> head(128 * 1024);
	{
		std::lock_guard<std::mutex> reader(reading);
		FILE* file = fopen(path.c_str(), "rb");
		if (!file)
			return photo;
		head.resize(fread(head.data(), 1, head.size(), file));
		fclose(file);
	}
	lm_exif exif;
	if (lm_exif_parse(head.data(), head.size(), &exif) != 0 || exif.thumb_length == 0 ||
		exif.thumb_offset + exif.thumb_length > head.size())
		return photo;
	std::vector<Rml::byte> rgba;
	Rml::Vector2i size, full;
	std::string error;
	if (!ui_decode_rgba_limit(head.data() + exif.thumb_offset, exif.thumb_length, 4096, 4096ull * 4096ull, 0, 0, false, rgba,
			size, full, error))
		return photo;
	// Premultiplied as the picture is, then upright.
	std::vector<unsigned char> pixels = ui_resize_premultiplied(rgba, size.x, size.y, size.x, size.y);
	int w = size.x, h = size.y;
	pixels = turn(pixels, w, h, exif.orientation);
	photo.container = pack(pixels, w, h);
	photo.width = w;
	photo.height = h;
	photo.ok = true;
	lm_log("photos: %s: preview %dx%d from its EXIF (%.0f ms)", path.c_str(), w, h, ms_since(start));
	return photo;
}

// An animated GIF or APNG: every frame decoded, made to fit and made ready, as a still is. False when it has one frame
// only (made as a still) or can't be read.
bool PhotoLoader::MakeAnimation(Photo& photo, const std::vector<unsigned char>& bytes)
{
	const auto start = std::chrono::steady_clock::now();
	UiAnimation animation;
	std::string error;
	if (!ui_decode_animation(bytes.data(), bytes.size(), MAX_ANIMATION, MAX_FRAMES, animation, error) ||
		animation.frames.size() < 2)
		return false;
	photo.decode_ms = ms_since(start);
	photo.source_width = animation.size.x;
	photo.source_height = animation.size.y;
	const double scale = std::min({ 1.0, (double)MAX_WIDTH / animation.size.x, (double)MAX_HEIGHT / animation.size.y });
	const int w = std::max(1, (int)(animation.size.x * scale + 0.5));
	const int h = std::max(1, (int)(animation.size.y * scale + 0.5));
	const auto resizing = std::chrono::steady_clock::now();
	for (size_t i = 0; i < animation.frames.size(); i++) {
		std::vector<unsigned char> frame =
			pack(ui_resize_premultiplied(animation.frames[i], animation.size.x, animation.size.y, w, h), w, h);
		animation.frames[i] = std::vector<Rml::byte>();
		if (i == 0) {
			photo.container = std::move(frame);
		} else {
			photo.more.push_back(std::move(frame));
			std::lock_guard<std::mutex> guard(lock);
			photo.more_names.push_back("lumen:photo/" + std::to_string(next_name++));
		}
	}
	photo.delays = animation.delays;
	photo.resize_ms = ms_since(resizing);
	photo.width = w;
	photo.height = h;
	photo.ok = true;
	lm_log("photos: %s: %dx%d animation of %u frames%s shown at %dx%d (read %.0f, decode %.0f, resize %.0f ms)", photo.path.c_str(),
		photo.source_width, photo.source_height, (unsigned)photo.delays.size(), animation.truncated ? ", cut short," : "", w, h,
		photo.read_ms, photo.decode_ms, photo.resize_ms);
	return true;
}

Photo PhotoLoader::Make(const std::string& path)
{
	Photo photo;
	photo.path = path;
	{
		std::lock_guard<std::mutex> guard(lock);
		photo.name = "lumen:photo/" + std::to_string(next_name++);
	}
	std::unique_lock<std::mutex> reader(reading);
	auto start = std::chrono::steady_clock::now();
	std::vector<unsigned char> bytes;
	if (FILE* file = fopen(path.c_str(), "rb")) {
		fseek(file, 0, SEEK_END);
		const long length = ftell(file);
		fseek(file, 0, SEEK_SET);
		if (length > 0 && (uint64_t)length <= MAX_FILE) {
			bytes.resize((size_t)length);
			if (fread(bytes.data(), 1, bytes.size(), file) != bytes.size())
				bytes.clear();
		} else if (length > 0) {
			photo.error = "the file is bigger than 64 MB";
		}
		photo.file_bytes = length > 0 ? (uint64_t)length : 0;
		fclose(file);
	}
	photo.read_ms = ms_since(start);
	reader.unlock();
	if (bytes.empty()) {
		if (photo.error.empty())
			photo.error = "can't read the file";
		lm_log("photos: %s: %s", path.c_str(), photo.error.c_str());
		return photo;
	}
	if (ui_is_animated(bytes.data(), bytes.size()) && MakeAnimation(photo, bytes))
		return photo;
	photo.has_exif = lm_exif_parse(bytes.data(), bytes.size(), &photo.exif) == 0;
	const int orientation = photo.has_exif ? photo.exif.orientation : 1;
	start = std::chrono::steady_clock::now();
	std::vector<Rml::byte> rgba;
	Rml::Vector2i size;
	Rml::Vector2i full;
	if (!ui_decode_rgba_limit(bytes.data(), bytes.size(), MAX_SIDE, MAX_PIXELS, MAX_WIDTH, MAX_HEIGHT, orientation >= 5, rgba,
			size, full, photo.error)) {
		photo.error = "can't show it: " + photo.error;
		lm_log("photos: %s: %s", path.c_str(), photo.error.c_str());
		return photo;
	}
	photo.decode_ms = ms_since(start);
	bytes.clear();
	bytes.shrink_to_fit();
	// Made smaller before it's turned, as it's the cheaper way round: the size it will be upright, then the size it is.
	const bool quarter = orientation >= 5;
	photo.source_width = quarter ? full.y : full.x;
	photo.source_height = quarter ? full.x : full.y;
	const double scale = std::min({ 1.0, (double)MAX_WIDTH / photo.source_width, (double)MAX_HEIGHT / photo.source_height });
	const int fit_w = std::max(1, (int)(photo.source_width * scale + 0.5));
	const int fit_h = std::max(1, (int)(photo.source_height * scale + 0.5));
	int w = quarter ? fit_h : fit_w, h = quarter ? fit_w : fit_h;
	start = std::chrono::steady_clock::now();
	std::vector<unsigned char> small = ui_resize_premultiplied(rgba, size.x, size.y, w, h);
	rgba.clear();
	rgba.shrink_to_fit();
	photo.resize_ms = ms_since(start);
	start = std::chrono::steady_clock::now();
	std::vector<unsigned char> upright = turn(small, w, h, orientation);
	photo.turn_ms = ms_since(start);
	photo.width = w;
	photo.height = h;
	photo.container = pack(upright, w, h);
	photo.ok = true;
	lm_log("photos: %s: %dx%d shown at %dx%d, orientation %d (decoded at %dx%d; read %.0f, decode %.0f, resize %.0f, turn %.0f ms)",
		path.c_str(), photo.source_width, photo.source_height, w, h, orientation, size.x, size.y, photo.read_ms,
		photo.decode_ms, photo.resize_ms, photo.turn_ms);
	return photo;
}

} // namespace lumen
