#include "ui_system.h"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/DecorationTypes.h>
#include <RmlUi/Core/Log.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

extern "C" {
#include "lm_platform.h"
}

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#include "stb_image.h"
#include "src/webp/decode.h"
#include "src/webp/demux.h"

namespace lumen {

double UiSystem::GetElapsedTime()
{
	static const uint64_t start = lm_now_ms();
	return (double)(lm_now_ms() - start) / 1000.0;
}

bool UiSystem::LogMessage(Rml::Log::Type type, const Rml::String& message)
{
	const char* kind = type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT ? "error: "
		: type == Rml::Log::LT_WARNING                                          ? "warning: "
																				: "";
	lm_log("rml: %s%s", kind, message.c_str());
	return true;
}

void UiSystem::JoinPath(Rml::String& translated_path, const Rml::String& document_path, const Rml::String& path)
{
	if (ui_path_absolute(path))
		translated_path = path;
	else
		Rml::SystemInterface::JoinPath(translated_path, document_path, path);
}

bool ui_path_absolute(const Rml::String& path)
{
	// A drive name ("hdd:") or a leading slash.
	return !path.empty() && (path[0] == '/' || path.find(':') != Rml::String::npos);
}

namespace {

double ms_between(std::chrono::steady_clock::time_point start, std::chrono::steady_clock::time_point end)
{
	return std::chrono::duration<double, std::milli>(end - start).count();
}

// A file read from disk, or one made in memory by the memory source.
struct UiFile {
	FILE* file = nullptr;
	std::vector<unsigned char> data;
	size_t at = 0;
};

UiFile* file_of(Rml::FileHandle handle)
{
	return reinterpret_cast<UiFile*>(handle);
}

} // namespace

UiFiles::UiFiles(Rml::String base) : base(std::move(base)) {}

void UiFiles::SetMemorySource(MemorySource source)
{
	memory = std::move(source);
}

Rml::FileHandle UiFiles::Open(const Rml::String& path)
{
	auto file = std::make_unique<UiFile>();
	if (path.rfind("lumen:", 0) == 0) {
		if (!memory || !memory(path, file->data))
			return 0;
	} else {
		Rml::String full = ui_path_absolute(path) ? path : base + path;
#ifdef LUMEN_OGXBOX
		// RmlUi joins with '/', which xsdk's files take but the original Xbox's drives don't.
		std::replace(full.begin(), full.end(), '/', '\\');
#endif
		file->file = fopen(full.c_str(), "rb");
		if (!file->file)
			return 0;
	}
	return reinterpret_cast<Rml::FileHandle>(file.release());
}

void UiFiles::Close(Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (file->file)
		fclose(file->file);
	delete file;
}

size_t UiFiles::Read(void* buffer, size_t size, Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (file->file)
		return fread(buffer, 1, size, file->file);
	const size_t take = std::min(size, file->data.size() - std::min(file->at, file->data.size()));
	memcpy(buffer, file->data.data() + file->at, take);
	file->at += take;
	return take;
}

bool UiFiles::Seek(Rml::FileHandle handle, long offset, int origin)
{
	UiFile* const file = file_of(handle);
	if (file->file)
		return fseek(file->file, offset, origin) == 0;
	const long from = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? (long)file->at : (long)file->data.size();
	if (from + offset < 0 || (size_t)(from + offset) > file->data.size())
		return false;
	file->at = (size_t)(from + offset);
	return true;
}

size_t UiFiles::Tell(Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (!file->file)
		return file->at;
	const long at = ftell(file->file);
	return at < 0 ? 0 : (size_t)at;
}

size_t UiFiles::Length(Rml::FileHandle handle)
{
	UiFile* const file = file_of(handle);
	if (!file->file)
		return file->data.size();
	FILE* const f = file->file;
	const long at = ftell(f);
	fseek(f, 0, SEEK_END);
	const long length = ftell(f);
	fseek(f, at, SEEK_SET);
	return length < 0 ? 0 : (size_t)length;
}

namespace {

uint32_t le32(const unsigned char* p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// A file's bytes through RmlUi's file interface.
bool read_all(const Rml::String& path, std::vector<unsigned char>& data)
{
	Rml::FileInterface* const files = Rml::GetFileInterface();
	const Rml::FileHandle file = files->Open(path);
	if (!file) {
		Rml::Log::Message(Rml::Log::LT_WARNING, "image %s: can't open it", path.c_str());
		return false;
	}
	data.resize(files->Length(file));
	const size_t read = files->Read(data.data(), data.size(), file);
	files->Close(file);
	return read == data.size();
}

// The DXT1 image in data, when it is one: its size and where its blocks start.
const unsigned char* dxt1_blocks(const std::vector<unsigned char>& data, Rml::Vector2i& size)
{
	if (data.size() < UI_DXT1_HEADER || memcmp(data.data(), UI_DXT1_MAGIC, sizeof UI_DXT1_MAGIC) != 0)
		return nullptr;
	const uint32_t width = le32(data.data() + 4), height = le32(data.data() + 8);
	if (width == 0 || height == 0 || width % 4 || height % 4 || width > 4096 || height > 4096 ||
		data.size() - UI_DXT1_HEADER < (size_t)width * height / 2)
		return nullptr;
	size = Rml::Vector2i((int)width, (int)height);
	return data.data() + UI_DXT1_HEADER;
}

// The premultiplied RGBA image in data, when it is one: its size and where its pixels start.
const unsigned char* rgba_pixels(const std::vector<unsigned char>& data, Rml::Vector2i& size)
{
	if (data.size() < UI_RGBA_HEADER || memcmp(data.data(), UI_RGBA_MAGIC, sizeof UI_RGBA_MAGIC) != 0)
		return nullptr;
	const uint32_t width = le32(data.data() + 4), height = le32(data.data() + 8);
	if (width == 0 || height == 0 || width > 4096 || height > 4096 ||
		data.size() - UI_RGBA_HEADER < (size_t)width * height * 4)
		return nullptr;
	size = Rml::Vector2i((int)width, (int)height);
	return data.data() + UI_RGBA_HEADER;
}

// The texels in data, when it is UI_ARGB_MAGIC's: its size and where they start.
const unsigned char* argb_pixels(const std::vector<unsigned char>& data, Rml::Vector2i& size)
{
	if (data.size() < UI_RGBA_HEADER || memcmp(data.data(), UI_ARGB_MAGIC, sizeof UI_ARGB_MAGIC) != 0)
		return nullptr;
	const uint32_t width = le32(data.data() + 4), height = le32(data.data() + 8);
	if (width == 0 || height == 0 || width > 4096 || height > 4096 ||
		data.size() - UI_RGBA_HEADER < (size_t)width * height * 4)
		return nullptr;
	size = Rml::Vector2i((int)width, (int)height);
	return data.data() + UI_RGBA_HEADER;
}

// Decoded and premultiplied, as RmlUi's renderers take it.
bool decode_premultiplied(const Rml::String& path, const std::vector<unsigned char>& data, std::vector<Rml::byte>& pixels,
	Rml::Vector2i& size)
{
	std::string error;
	if (!ui_decode_rgba(data.data(), data.size(), pixels, size, error)) {
		Rml::Log::Message(Rml::Log::LT_WARNING, "image %s: can't decode it (%s)", path.c_str(), error.c_str());
		return false;
	}
	for (size_t i = 0; i < pixels.size(); i += 4) {
		const unsigned a = pixels[i + 3];
		for (size_t c = 0; c < 3; c++)
			pixels[i + c] = (Rml::byte)((pixels[i + c] * a + 127) / 255);
	}
	return true;
}

} // namespace

bool ui_decode_rgba(const unsigned char* data, size_t bytes, std::vector<Rml::byte>& rgba, Rml::Vector2i& size,
	std::string& error)
{
	Rml::Vector2i full;
	return ui_decode_rgba_limit(data, bytes, 4096, 4096ull * 4096ull, 0, 0, false, rgba, size, full, error);
}

bool ui_decode_rgba_limit(const unsigned char* data, size_t bytes, int max_side, uint64_t max_pixels, int box_width,
	int box_height, bool turned, std::vector<Rml::byte>& rgba, Rml::Vector2i& size, Rml::Vector2i& full,
	std::string& error)
{
	int width = 0, height = 0, channels = 0;
	// WebP, which stb_image has no part of: "RIFF", a size, "WEBP".
	if (bytes >= 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0) {
		WebPBitstreamFeatures features;
		if (WebPGetFeatures(data, bytes, &features) != VP8_STATUS_OK) {
			error = "not a WebP picture it can read";
			return false;
		}
		if (features.has_animation) {
			// As a still, an animated WebP is its first frame.
			UiAnimation animation;
			const uint64_t canvas = (uint64_t)features.width * (uint64_t)features.height;
			if (features.width > max_side || features.height > max_side || canvas > max_pixels) {
				error = std::to_string(features.width) + "x" + std::to_string(features.height) + " is bigger than it can show";
				return false;
			}
			if (!ui_decode_animation(data, bytes, canvas * 4, 1, animation, error))
				return false;
			rgba = std::move(animation.frames[0]);
			size = full = animation.size;
			return true;
		}
		width = features.width;
		height = features.height;
		if (width > max_side || height > max_side || (uint64_t)width * (uint64_t)height > max_pixels) {
			error = std::to_string(width) + "x" + std::to_string(height) + " is bigger than it can show";
			return false;
		}
		uint8_t* pixels = WebPDecodeRGBA(data, bytes, &width, &height);
		if (!pixels) {
			error = "can't decode the WebP";
			return false;
		}
		rgba.assign(pixels, pixels + (size_t)width * (size_t)height * 4);
		WebPFree(pixels);
		size = full = Rml::Vector2i(width, height);
		return true;
	}
	// Before decoding, so a huge image fails here rather than in a malloc of hundreds of megabytes.
	if (!stbi_info_from_memory(data, (int)bytes, &width, &height, &channels)) {
		error = stbi_failure_reason();
		return false;
	}
	if (width > max_side || height > max_side || (uint64_t)width * (uint64_t)height > max_pixels) {
		error = std::to_string(width) + "x" + std::to_string(height) + " is bigger than it can show";
		return false;
	}
	full = Rml::Vector2i(width, height);
	int shift = 0;
	if (box_width > 0 && bytes > 2 && data[0] == 0xFF && data[1] == 0xD8) {
		const int upright_w = turned ? height : width, upright_h = turned ? width : height;
		const double scale = std::min({ 1.0, (double)box_width / upright_w, (double)box_height / upright_h });
		const int need_w = std::max(1, (int)(upright_w * scale + 0.5)), need_h = std::max(1, (int)(upright_h * scale + 0.5));
		while (shift < 3 && ((upright_w + (2 << shift) - 1) >> (shift + 1)) >= need_w &&
			((upright_h + (2 << shift) - 1) >> (shift + 1)) >= need_h)
			shift++;
	}
	unsigned char* pixels = stbi_load_jpeg_scaled_from_memory(data, (int)bytes, &width, &height, &channels, 4, shift);
	if (!pixels) {
		error = stbi_failure_reason();
		return false;
	}
	rgba.assign(pixels, pixels + (size_t)width * (size_t)height * 4);
	stbi_image_free(pixels);
	size = Rml::Vector2i(width, height);
	return true;
}

namespace {

uint32_t be32(const unsigned char* p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void put_be32(std::vector<unsigned char>& out, uint32_t v)
{
	for (int shift = 24; shift >= 0; shift -= 8)
		out.push_back((unsigned char)(v >> shift));
}

// How long a frame stays: browsers show a frame given none, or a hundredth of a second, for a tenth.
int frame_delay(int ms)
{
	return ms <= 10 ? 100 : ms;
}

// One PNG chunk of an APNG's.
struct PngChunk {
	char type[5];
	const unsigned char* data;
	uint32_t length;
};

// The next chunk at *at, whose CRC isn't checked (stb_image doesn't either).
bool next_chunk(const unsigned char* data, size_t bytes, size_t* at, PngChunk* chunk)
{
	if (*at + 12 > bytes)
		return false;
	chunk->length = be32(data + *at);
	if (chunk->length > bytes - *at - 12)
		return false;
	memcpy(chunk->type, data + *at + 4, 4);
	chunk->type[4] = '\0';
	chunk->data = data + *at + 8;
	*at += 12 + (size_t)chunk->length;
	return true;
}

void add_chunk(std::vector<unsigned char>& png, const char* type, const unsigned char* data, size_t length)
{
	put_be32(png, (uint32_t)length);
	png.insert(png.end(), type, type + 4);
	png.insert(png.end(), data, data + length);
	put_be32(png, 0);
}

// source over destination, straight (not premultiplied) RGBA, in place.
void blend_over(Rml::byte* dst, const Rml::byte* src)
{
	const unsigned sa = src[3];
	if (sa == 255) {
		memcpy(dst, src, 4);
		return;
	}
	if (sa == 0)
		return;
	const unsigned da = dst[3];
	const unsigned weighted = da * (255 - sa) / 255;
	const unsigned out_a = sa + weighted;
	for (int c = 0; c < 3; c++)
		dst[c] = (Rml::byte)((src[c] * sa + dst[c] * weighted) / out_a);
	dst[3] = (Rml::byte)out_a;
}

bool decode_apng(const unsigned char* data, size_t bytes, uint64_t max_bytes, size_t max_frames, UiAnimation& out,
	std::string& error)
{
	struct Frame {
		uint32_t w = 0, h = 0, x = 0, y = 0;
		int delay = 100;
		int dispose = 0, blend = 0;
		std::vector<unsigned char> compressed;
	};
	std::vector<Frame> frames;
	std::vector<unsigned char> header, palette, trns;
	uint32_t width = 0, height = 0;
	bool animated = false, in_default = true;
	size_t at = 8;
	PngChunk chunk;
	while (next_chunk(data, bytes, &at, &chunk)) {
		const std::string type = chunk.type;
		if (type == "IHDR" && chunk.length == 13) {
			header.assign(chunk.data, chunk.data + 13);
			width = be32(chunk.data);
			height = be32(chunk.data + 4);
		} else if (type == "PLTE") {
			palette.assign(chunk.data, chunk.data + chunk.length);
		} else if (type == "tRNS") {
			trns.assign(chunk.data, chunk.data + chunk.length);
		} else if (type == "acTL") {
			animated = true;
		} else if (type == "fcTL" && chunk.length >= 26) {
			Frame f;
			f.w = be32(chunk.data + 4);
			f.h = be32(chunk.data + 8);
			f.x = be32(chunk.data + 12);
			f.y = be32(chunk.data + 16);
			const unsigned num = (unsigned)chunk.data[20] << 8 | chunk.data[21];
			const unsigned den = (unsigned)chunk.data[22] << 8 | chunk.data[23];
			f.delay = frame_delay((int)(num * 1000u / (den ? den : 100u)));
			f.dispose = chunk.data[24];
			f.blend = chunk.data[25];
			if (f.w == 0 || f.h == 0 || f.x > width || f.y > height || f.w > width - f.x || f.h > height - f.y) {
				error = "a frame doesn't fit the picture";
				return false;
			}
			frames.push_back(std::move(f));
			in_default = false;
		} else if (type == "IDAT") {
			// Part of the animation when a frame's header came first; else the picture shown by those that can't animate.
			if (!in_default && !frames.empty())
				frames.back().compressed.insert(frames.back().compressed.end(), chunk.data, chunk.data + chunk.length);
		} else if (type == "fdAT" && chunk.length > 4 && !frames.empty()) {
			frames.back().compressed.insert(frames.back().compressed.end(), chunk.data + 4, chunk.data + chunk.length);
		} else if (type == "IEND") {
			break;
		}
	}
	if (!animated || header.empty() || frames.empty() || width == 0 || height == 0) {
		error = "not an animated PNG";
		return false;
	}
	const uint64_t canvas_bytes = (uint64_t)width * height * 4;
	out.size = Rml::Vector2i((int)width, (int)height);
	std::vector<Rml::byte> canvas((size_t)canvas_bytes, 0), before;
	for (size_t i = 0; i < frames.size(); i++) {
		const Frame& f = frames[i];
		if (out.frames.size() >= max_frames || (out.frames.size() + 1) * canvas_bytes > max_bytes) {
			out.truncated = true;
			break;
		}
		// The frame as a PNG of its own, which stb_image decodes.
		std::vector<unsigned char> png = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
		std::vector<unsigned char> ihdr = header;
		for (int k = 0; k < 4; k++) {
			ihdr[(size_t)k] = (unsigned char)(f.w >> (24 - 8 * k));
			ihdr[(size_t)4 + k] = (unsigned char)(f.h >> (24 - 8 * k));
		}
		add_chunk(png, "IHDR", ihdr.data(), ihdr.size());
		if (!palette.empty())
			add_chunk(png, "PLTE", palette.data(), palette.size());
		if (!trns.empty())
			add_chunk(png, "tRNS", trns.data(), trns.size());
		add_chunk(png, "IDAT", f.compressed.data(), f.compressed.size());
		add_chunk(png, "IEND", nullptr, 0);
		int w = 0, h = 0, channels = 0;
		unsigned char* pixels = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &channels, 4);
		if (!pixels || (uint32_t)w != f.w || (uint32_t)h != f.h) {
			if (pixels)
				stbi_image_free(pixels);
			error = std::string("can't decode a frame (") + stbi_failure_reason() + ")";
			if (out.frames.empty())
				return false;
			out.truncated = true;
			break;
		}
		// The last frame's disposal, before this one is drawn: nothing, to transparent, or back to what was under it.
		if (i > 0) {
			const Frame& last = frames[i - 1];
			if (last.dispose == 1 || (last.dispose == 2 && before.empty())) {
				for (uint32_t row = 0; row < last.h; row++)
					memset(&canvas[((size_t)(last.y + row) * width + last.x) * 4], 0, (size_t)last.w * 4);
			} else if (last.dispose == 2) {
				canvas = before;
			}
		}
		before = f.dispose == 2 ? canvas : std::vector<Rml::byte>();
		for (uint32_t row = 0; row < f.h; row++) {
			Rml::byte* dst = &canvas[((size_t)(f.y + row) * width + f.x) * 4];
			const Rml::byte* src = pixels + (size_t)row * f.w * 4;
			if (f.blend == 0) {
				memcpy(dst, src, (size_t)f.w * 4);
			} else {
				for (uint32_t col = 0; col < f.w; col++)
					blend_over(dst + col * 4, src + col * 4);
			}
		}
		stbi_image_free(pixels);
		out.frames.push_back(canvas);
		out.delays.push_back(f.delay);
	}
	return !out.frames.empty();
}

bool decode_gif(const unsigned char* data, size_t bytes, uint64_t max_bytes, size_t max_frames, UiAnimation& out,
	std::string& error)
{
	stbi__context context;
	stbi__start_mem(&context, data, (int)bytes);
	if (!stbi__gif_test(&context)) {
		error = "not a GIF";
		return false;
	}
	stbi__gif* gif = (stbi__gif*)stbi__malloc(sizeof(stbi__gif));
	if (!gif) {
		error = "out of memory";
		return false;
	}
	memset(gif, 0, sizeof(stbi__gif));
	stbi_uc* saved = nullptr;
	for (;;) {
		int channels = 0;
		stbi_uc* pixels = stbi__gif_load_next(&context, gif, &channels, 4, saved);
		if (pixels == (stbi_uc*)&context)
			break;
		if (!pixels) {
			if (out.frames.empty())
				error = stbi_failure_reason() ? stbi_failure_reason() : "can't decode the GIF";
			else
				out.truncated = true;
			break;
		}
		const uint64_t frame_bytes = (uint64_t)gif->w * gif->h * 4;
		if (out.frames.size() >= max_frames || (out.frames.size() + 1) * frame_bytes > max_bytes) {
			out.truncated = true;
			break;
		}
		out.size = Rml::Vector2i(gif->w, gif->h);
		out.frames.emplace_back(pixels, pixels + frame_bytes);
		out.delays.push_back(frame_delay(gif->delay));
		// A frame disposed of by going back to what was before it isn't what the next one is drawn over.
		if ((gif->eflags & 0x1c) != 0x0c)
			saved = out.frames.back().data();
	}
	STBI_FREE(gif->out);
	STBI_FREE(gif);
	return !out.frames.empty();
}

// An animated WebP: libwebp's animation decoder composites each frame onto the canvas (straight RGBA) as the file says.
bool decode_webp(const unsigned char* data, size_t bytes, uint64_t max_bytes, size_t max_frames, UiAnimation& out,
	std::string& error)
{
	WebPData webp = { data, bytes };
	WebPAnimDecoderOptions options;
	if (!WebPAnimDecoderOptionsInit(&options)) {
		error = "can't decode the WebP";
		return false;
	}
	options.color_mode = MODE_RGBA;
	options.use_threads = 0;
	WebPAnimDecoder* decoder = WebPAnimDecoderNew(&webp, &options);
	if (!decoder) {
		error = "not a WebP picture it can read";
		return false;
	}
	WebPAnimInfo info;
	if (!WebPAnimDecoderGetInfo(decoder, &info)) {
		error = "can't decode the WebP";
		WebPAnimDecoderDelete(decoder);
		return false;
	}
	const uint64_t frame_bytes = (uint64_t)info.canvas_width * info.canvas_height * 4;
	if (info.canvas_width > 16384 || info.canvas_height > 16384 || info.canvas_width * (uint64_t)info.canvas_height > 40000000 ||
		frame_bytes > max_bytes) {
		error = std::to_string(info.canvas_width) + "x" + std::to_string(info.canvas_height) + " is bigger than it can show";
		WebPAnimDecoderDelete(decoder);
		return false;
	}
	out.size = Rml::Vector2i((int)info.canvas_width, (int)info.canvas_height);
	int previous = 0;
	while (WebPAnimDecoderHasMoreFrames(decoder)) {
		uint8_t* pixels = nullptr;
		int end = 0;
		if (!WebPAnimDecoderGetNext(decoder, &pixels, &end)) {
			if (out.frames.empty())
				error = "can't decode the WebP";
			else
				out.truncated = true;
			break;
		}
		if (out.frames.size() >= max_frames || (out.frames.size() + 1) * frame_bytes > max_bytes) {
			out.truncated = true;
			break;
		}
		out.frames.emplace_back(pixels, pixels + frame_bytes);
		out.delays.push_back(frame_delay(end - previous));
		previous = end;
	}
	WebPAnimDecoderDelete(decoder);
	return !out.frames.empty();
}

} // namespace

// A WebP with the animation flag, in its VP8X header: "RIFF", a size, "WEBP", "VP8X", a size, then the flags.
static bool webp_animated(const unsigned char* data, size_t bytes)
{
	return bytes >= 21 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBPVP8X", 8) == 0 && (data[20] & 0x02) != 0;
}

bool ui_is_animated(const unsigned char* data, size_t bytes)
{
	if (bytes >= 6 && memcmp(data, "GIF8", 4) == 0)
		return true;
	if (webp_animated(data, bytes))
		return true;
	if (bytes < 8 || memcmp(data, "\x89PNG\r\n\x1a\n", 8) != 0)
		return false;
	size_t at = 8;
	PngChunk chunk;
	while (next_chunk(data, bytes, &at, &chunk)) {
		if (strcmp(chunk.type, "acTL") == 0)
			return true;
		if (strcmp(chunk.type, "IDAT") == 0 || strcmp(chunk.type, "IEND") == 0)
			break;
	}
	return false;
}

bool ui_decode_animation(const unsigned char* data, size_t bytes, uint64_t max_bytes, size_t max_frames, UiAnimation& out,
	std::string& error)
{
	out = UiAnimation();
	if (bytes >= 4 && memcmp(data, "GIF8", 4) == 0)
		return decode_gif(data, bytes, max_bytes, max_frames, out, error);
	if (webp_animated(data, bytes))
		return decode_webp(data, bytes, max_bytes, max_frames, out, error);
	return decode_apng(data, bytes, max_bytes, max_frames, out, error);
}

std::vector<unsigned char> ui_resize_premultiplied(const std::vector<Rml::byte>& rgba, int source_width, int source_height,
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
					if (p[3] == 255) {
						// Opaque, as a photograph is: no division by 255 for each pixel.
						sum[0] += p[0];
						sum[1] += p[1];
						sum[2] += p[2];
						sum[3] += 255;
					} else {
						for (int c = 0; c < 3; c++)
							sum[c] += (uint32_t)p[c] * p[3] / 255;
						sum[3] += p[3];
					}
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

void ui_rgba_header(unsigned char* out, int width, int height)
{
	ui_dxt1_header(out, width, height);
	memcpy(out, UI_RGBA_MAGIC, sizeof UI_RGBA_MAGIC);
}

void ui_argb_header(unsigned char* out, int width, int height)
{
	ui_dxt1_header(out, width, height);
	memcpy(out, UI_ARGB_MAGIC, sizeof UI_ARGB_MAGIC);
}

void ui_dxt1_header(unsigned char* out, int width, int height)
{
	memcpy(out, UI_DXT1_MAGIC, sizeof UI_DXT1_MAGIC);
	for (int i = 0; i < 4; i++) {
		out[4 + i] = (unsigned char)((uint32_t)width >> (8 * i));
		out[8 + i] = (unsigned char)((uint32_t)height >> (8 * i));
	}
}

void ui_dxt1_to_rgba(const unsigned char* blocks, int width, int height, std::vector<Rml::byte>& rgba)
{
	rgba.assign((size_t)width * (size_t)height * 4, 0);
	const int across = width / 4;
	for (int by = 0; by < height / 4; by++) {
		for (int bx = 0; bx < across; bx++) {
			const unsigned char* b = blocks + ((size_t)by * across + bx) * 8;
			const unsigned c[2] = { (unsigned)b[0] | (unsigned)b[1] << 8, (unsigned)b[2] | (unsigned)b[3] << 8 };
			// The two colours from their 5, 6 and 5 bits, and the two between them (or one and transparent black).
			Rml::byte palette[4][4];
			for (int i = 0; i < 2; i++) {
				const unsigned r = c[i] >> 11 & 31, g = c[i] >> 5 & 63, bl = c[i] & 31;
				palette[i][0] = (Rml::byte)(r * 255 / 31);
				palette[i][1] = (Rml::byte)(g * 255 / 63);
				palette[i][2] = (Rml::byte)(bl * 255 / 31);
				palette[i][3] = 255;
			}
			for (int k = 0; k < 3; k++) {
				if (c[0] > c[1]) {
					palette[2][k] = (Rml::byte)((2 * palette[0][k] + palette[1][k]) / 3);
					palette[3][k] = (Rml::byte)((palette[0][k] + 2 * palette[1][k]) / 3);
				} else {
					palette[2][k] = (Rml::byte)((palette[0][k] + palette[1][k]) / 2);
					palette[3][k] = 0;
				}
			}
			palette[2][3] = 255;
			palette[3][3] = c[0] > c[1] ? 255 : 0;
			for (int y = 0; y < 4; y++) {
				for (int x = 0; x < 4; x++) {
					const int index = b[4 + y] >> (2 * x) & 3;
					memcpy(&rgba[(((size_t)by * 4 + y) * width + bx * 4 + x) * 4], palette[index], 4);
				}
			}
		}
	}
}

UiImageTimes ui_image_times;

bool ui_load_image(const Rml::String& path, std::vector<Rml::byte>& pixels, Rml::Vector2i& size)
{
	std::vector<unsigned char> data;
	const auto start = std::chrono::steady_clock::now();
	const bool read = read_all(path, data);
	const auto decoding = std::chrono::steady_clock::now();
	ui_image_times.images++;
	ui_image_times.current_ms = ms_between(start, decoding);
	ui_image_times.read_ms += ui_image_times.current_ms;
	if (!read)
		return false;
	bool ok = true;
	if (const unsigned char* blocks = dxt1_blocks(data, size))
		ui_dxt1_to_rgba(blocks, size.x, size.y, pixels);
	else if (const unsigned char* rgba = rgba_pixels(data, size))
		pixels.assign(rgba, rgba + (size_t)size.x * size.y * 4);
	else
		ok = decode_premultiplied(path, data, pixels, size);
	const double decode_ms = ms_between(decoding, std::chrono::steady_clock::now());
	ui_image_times.decode_ms += decode_ms;
	ui_image_times.current_ms += decode_ms;
	return ok;
}

bool ui_load_image_native(const Rml::String& path, UiImage& image)
{
	std::vector<unsigned char> data;
	const auto start = std::chrono::steady_clock::now();
	const bool read = read_all(path, data);
	const auto decoding = std::chrono::steady_clock::now();
	ui_image_times.images++;
	ui_image_times.current_ms = ms_between(start, decoding);
	ui_image_times.read_ms += ui_image_times.current_ms;
	if (!read)
		return false;
	bool ok = true;
	if (const unsigned char* blocks = dxt1_blocks(data, image.size)) {
		image.dxt1 = true;
		image.data.assign(blocks, blocks + (size_t)image.size.x * image.size.y / 2);
	} else if (argb_pixels(data, image.size)) {
		// Moved, not copied: it's megabytes, and a copy is time the main thread hasn't got.
		image.dxt1 = false;
		image.argb = true;
		data.erase(data.begin(), data.begin() + UI_RGBA_HEADER);
		image.data = std::move(data);
	} else if (const unsigned char* rgba = rgba_pixels(data, image.size)) {
		image.dxt1 = false;
		image.data.assign(rgba, rgba + (size_t)image.size.x * image.size.y * 4);
	} else {
		image.dxt1 = false;
		ok = decode_premultiplied(path, data, image.data, image.size);
	}
	const double decode_ms = ms_between(decoding, std::chrono::steady_clock::now());
	ui_image_times.decode_ms += decode_ms;
	ui_image_times.current_ms += decode_ms;
	return ok;
}

void ui_image_uploaded(const Rml::String& path, double ms)
{
	UiImageTimes& t = ui_image_times;
	t.upload_ms += ms;
	if (t.current_ms + ms > t.slowest_ms) {
		t.slowest_ms = t.current_ms + ms;
		t.slowest = path;
	}
	t.current_ms = 0;
}

std::string ui_image_times_text()
{
	const UiImageTimes& t = ui_image_times;
	if (!t.images)
		return std::string();
	char text[512];
	snprintf(text, sizeof text, "; %u image%s: reading %.0f, decoding %.0f, uploading %.0f, the slowest %s (%.0f)", t.images,
		t.images == 1 ? "" : "s", t.read_ms, t.decode_ms, t.upload_ms, t.slowest.c_str(), t.slowest_ms);
	return text;
}

bool ui_gradient_compile(const Rml::String& name, const Rml::Dictionary& parameters, UiGradient& gradient)
{
	const bool repeating = Rml::Get(parameters, "repeating", false);
	if (name == "linear-gradient") {
		gradient.kind = repeating ? UiGradient::REPEATING_LINEAR : UiGradient::LINEAR;
		gradient.p = Rml::Get(parameters, "p0", Rml::Vector2f(0.0f));
		gradient.v = Rml::Get(parameters, "p1", Rml::Vector2f(0.0f)) - gradient.p;
	} else if (name == "radial-gradient") {
		gradient.kind = repeating ? UiGradient::REPEATING_RADIAL : UiGradient::RADIAL;
		gradient.p = Rml::Get(parameters, "center", Rml::Vector2f(0.0f));
		gradient.v = Rml::Vector2f(1.0f) / Rml::Get(parameters, "radius", Rml::Vector2f(1.0f));
	} else if (name == "conic-gradient") {
		gradient.kind = repeating ? UiGradient::REPEATING_CONIC : UiGradient::CONIC;
		gradient.p = Rml::Get(parameters, "center", Rml::Vector2f(0.0f));
		const float angle = Rml::Get(parameters, "angle", 0.0f);
		gradient.v = Rml::Vector2f(std::cos(angle), std::sin(angle));
	} else {
		static bool said = false;
		// Lumen's own (ui_model.h) are for the renderers that have them, and their elements see to it.
		if (!said && name.compare(0, 6, "lumen-") != 0) {
			lm_log("ui: the renderer draws gradients, not the shader \"%s\"", name.c_str());
			said = true;
		}
		return false;
	}
	auto it = parameters.find("color_stop_list");
	if (it == parameters.end() || it->second.GetType() != Rml::Variant::COLORSTOPLIST)
		return false;
	const Rml::ColorStopList& list = it->second.GetReference<Rml::ColorStopList>();
	gradient.stops = std::min((int)list.size(), UiGradient::MAX_STOPS);
	if (gradient.stops == 0)
		return false;
	bool one_colour = true;
	for (int i = 0; i < gradient.stops; i++) {
		gradient.positions[i] = list[(size_t)i].position.number;
		for (int c = 0; c < 4; c++)
			gradient.colours[i][c] = list[(size_t)i].color[c] / 255.0f;
		one_colour = one_colour && list[(size_t)i].color == list[0].color;
	}
	// The same colour all the way, as the background is until Background, bottom is set: one stop, nothing to work out.
	if (one_colour)
		gradient.stops = 1;
	return true;
}

void ui_gradient_colour(const UiGradient& g, Rml::Vector2f point, float out[4])
{
	if (g.stops == 1) {
		std::copy(g.colours[0], g.colours[0] + 4, out);
		return;
	}
	const Rml::Vector2f d = point - g.p;
	float t = 0.0f;
	switch (g.kind) {
	case UiGradient::LINEAR:
	case UiGradient::REPEATING_LINEAR: {
		const float length = g.v.x * g.v.x + g.v.y * g.v.y;
		t = length > 0.0f ? (g.v.x * d.x + g.v.y * d.y) / length : 0.0f;
		break;
	}
	case UiGradient::RADIAL:
	case UiGradient::REPEATING_RADIAL:
		t = std::sqrt(g.v.x * d.x * g.v.x * d.x + g.v.y * d.y * g.v.y * d.y);
		break;
	default: {
		const float x = g.v.x * d.x + g.v.y * d.y, y = -g.v.y * d.x + g.v.x * d.y;
		t = 0.5f + std::atan2(-x, y) / (2.0f * 3.14159265f);
		break;
	}
	}
	if (g.kind >= UiGradient::REPEATING_LINEAR) {
		const float t0 = g.positions[0], span = g.positions[g.stops - 1] - t0;
		if (span > 0.0f)
			t = t0 + (t - t0) - span * std::floor((t - t0) / span);
	}
	// Each stop eased into from the last, as smoothstep does.
	std::copy(g.colours[0], g.colours[0] + 4, out);
	for (int i = 1; i < g.stops; i++) {
		const float a = g.positions[i - 1], b = g.positions[i];
		float k = b > a ? std::clamp((t - a) / (b - a), 0.0f, 1.0f) : (t < a ? 0.0f : 1.0f);
		k = k * k * (3.0f - 2.0f * k);
		for (int c = 0; c < 4; c++)
			out[c] += (g.colours[i][c] - out[c]) * k;
	}
}

// The two halves of ui_gradient_colour, for a renderer that works out where a vertex falls along a linear gradient and
// samples a ramp of the colours (render_pbkit.cpp). Copies of its arithmetic rather than its parts, so the software
// renderer's pixels, which the tests compare exactly, can't change.
float ui_gradient_param(const UiGradient& g, Rml::Vector2f point)
{
	const Rml::Vector2f d = point - g.p;
	switch (g.kind) {
	case UiGradient::LINEAR:
	case UiGradient::REPEATING_LINEAR: {
		const float length = g.v.x * g.v.x + g.v.y * g.v.y;
		return length > 0.0f ? (g.v.x * d.x + g.v.y * d.y) / length : 0.0f;
	}
	case UiGradient::RADIAL:
	case UiGradient::REPEATING_RADIAL:
		return std::sqrt(g.v.x * d.x * g.v.x * d.x + g.v.y * d.y * g.v.y * d.y);
	default: {
		const float x = g.v.x * d.x + g.v.y * d.y, y = -g.v.y * d.x + g.v.x * d.y;
		return 0.5f + std::atan2(-x, y) / (2.0f * 3.14159265f);
	}
	}
}

void ui_gradient_colour_at(const UiGradient& g, float t, float out[4])
{
	if (g.stops == 1) {
		std::copy(g.colours[0], g.colours[0] + 4, out);
		return;
	}
	if (g.kind >= UiGradient::REPEATING_LINEAR) {
		const float t0 = g.positions[0], span = g.positions[g.stops - 1] - t0;
		if (span > 0.0f)
			t = t0 + (t - t0) - span * std::floor((t - t0) / span);
	}
	// Each stop eased into from the last, as smoothstep does.
	std::copy(g.colours[0], g.colours[0] + 4, out);
	for (int i = 1; i < g.stops; i++) {
		const float a = g.positions[i - 1], b = g.positions[i];
		float k = b > a ? std::clamp((t - a) / (b - a), 0.0f, 1.0f) : (t < a ? 0.0f : 1.0f);
		k = k * k * (3.0f - 2.0f * k);
		for (int c = 0; c < 4; c++)
			out[c] += (g.colours[i][c] - out[c]) * k;
	}
}

} // namespace lumen
