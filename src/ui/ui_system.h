#pragma once
// What RmlUi needs from Lumen besides drawing and fonts: the clock and log (lm_platform.h), files read from Lumen's
// folder, and images decoded for the renderers.

#include <RmlUi/Core/Dictionary.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/SystemInterface.h>
#include <RmlUi/Core/Types.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lumen {

class UiSystem final : public Rml::SystemInterface {
public:
	double GetElapsedTime() override;
	bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;
	// Absolute paths ("hdd:\\Games\\...", "/home/...") are kept as they are, so images can come from game folders;
	// RmlUi's own join would make a leading slash relative to Lumen's folder.
	void JoinPath(Rml::String& translated_path, const Rml::String& document_path, const Rml::String& path) override;
};

// Relative paths are taken from base, Lumen's folder (game:\ on the console); RmlUi joins them with '/', which xsdk's
// files take as well as '\'. Paths starting "lumen:" aren't files: their bytes come from the memory source.
class UiFiles final : public Rml::FileInterface {
public:
	// Fills data with the bytes a "lumen:" path names; false when there are none.
	using MemorySource = std::function<bool(const Rml::String& path, std::vector<unsigned char>& data)>;

	explicit UiFiles(Rml::String base);
	void SetMemorySource(MemorySource source);
	Rml::FileHandle Open(const Rml::String& path) override;
	void Close(Rml::FileHandle file) override;
	size_t Read(void* buffer, size_t size, Rml::FileHandle file) override;
	bool Seek(Rml::FileHandle file, long offset, int origin) override;
	size_t Tell(Rml::FileHandle file) override;
	size_t Length(Rml::FileHandle file) override;

private:
	Rml::String base;
	MemorySource memory;
};

// A PNG, JPEG, TGA or BMP file through RmlUi's file interface, as RGBA bytes with premultiplied alpha, as RmlUi's
// renderers take them; false when it can't be read or decoded. A DXT1 image (below) comes out as RGBA too.
bool ui_load_image(const Rml::String& path, std::vector<Rml::byte>& pixels, Rml::Vector2i& size);

// An image as a renderer that samples DXT1 takes it: DXT1 blocks as a .dds file holds them, or premultiplied RGBA.
struct UiImage {
	bool dxt1 = false;
	// data is texels of 0xAARRGGBB, premultiplied, as the console's A8R8G8B8 texture holds them (UI_ARGB_MAGIC below).
	bool argb = false;
	std::vector<Rml::byte> data;
	Rml::Vector2i size;
};
bool ui_load_image_native(const Rml::String& path, UiImage& image);

// The images loaded since the shell last cleared it (each frame's update and drawing) and where their time went, for a
// slow frame's line in the log. The loads above add their reading and decoding, a renderer its upload through
// ui_image_uploaded. Only the main thread touches it.
struct UiImageTimes {
	unsigned images = 0;
	double read_ms = 0, decode_ms = 0, upload_ms = 0;
	// The image being loaded: its reading and decoding so far.
	double current_ms = 0;
	Rml::String slowest;
	double slowest_ms = 0;
};
extern UiImageTimes ui_image_times;
// A renderer's texture made of the image just loaded from path, in ms.
void ui_image_uploaded(const Rml::String& path, double ms);
// "; 3 images: reading 70, decoding 0, uploading 5, the slowest lumen:cover/6 (40)", or empty for none.
std::string ui_image_times_text();

// A DXT1 image as the cover cache (ui_covers.h) gives it: UI_DXT1_MAGIC, its width and height as 32-bit little-endian
// numbers, each a multiple of 4, then its blocks, 8 bytes each, rows of blocks top first.
constexpr char UI_DXT1_MAGIC[4] = { 'L', 'M', 'C', '1' };
constexpr size_t UI_DXT1_HEADER = 12;
// The header for width by height, into the first UI_DXT1_HEADER bytes of out.
void ui_dxt1_header(unsigned char* out, int width, int height);
// DXT1 blocks as opaque RGBA.
void ui_dxt1_to_rgba(const unsigned char* blocks, int width, int height, std::vector<Rml::byte>& rgba);
// An image as the picture cache (ui_covers.h) gives it, kept as it is so its transparency stays: UI_RGBA_MAGIC, its
// width and height as 32-bit little-endian numbers, then its pixels, premultiplied RGBA, rows top first.
constexpr char UI_RGBA_MAGIC[4] = { 'L', 'M', 'R', '1' };
constexpr size_t UI_RGBA_HEADER = 12;
void ui_rgba_header(unsigned char* out, int width, int height);
// An image made ready for the console's texture, by a thread that isn't the main one (the photo viewer's): UI_ARGB_MAGIC,
// the same header, then width by height 32-bit texels of 0xAARRGGBB, premultiplied, as the CPU holds them.
constexpr char UI_ARGB_MAGIC[4] = { 'L', 'M', 'A', '1' };
void ui_argb_header(unsigned char* out, int width, int height);

// An image file's bytes as straight (not premultiplied) RGBA, for the cover cache's thread: it touches nothing of
// RmlUi's. false with why in error.
bool ui_decode_rgba(const unsigned char* data, size_t bytes, std::vector<Rml::byte>& rgba, Rml::Vector2i& size,
	std::string& error);
// The same for pictures bigger than a cover: up to max_side pixels on a side and max_pixels in all (the check is made
// before the pixels are, so a huge one fails here rather than in a malloc of hundreds of megabytes).
// A JPEG is decoded smaller when the picture will be shown no bigger than box_width by box_height (upright; a quarter
// turn, turned, swaps its width and height): by 1/2, 1/4 or 1/8, the most that leaves it at least as big as it will be
// shown, which is much quicker than decoding all of it and loses nothing that shows. 0 for box_width: decode it all.
// full is the picture's own size, and size what was decoded.
bool ui_decode_rgba_limit(const unsigned char* data, size_t bytes, int max_side, uint64_t max_pixels, int box_width,
	int box_height, bool turned, std::vector<Rml::byte>& rgba, Rml::Vector2i& size, Rml::Vector2i& full,
	std::string& error);
// RGBA with straight alpha resized to width by height, each pixel the average of those it covers in the source, and
// premultiplied. For the covers' and the photos' thread: it touches nothing of RmlUi's.
// An animated GIF, APNG (an animated PNG) or WebP: every frame as the whole picture (straight RGBA, the canvas's size), as it
// is when shown, and how long each stays, in ms.
struct UiAnimation {
	Rml::Vector2i size;
	std::vector<std::vector<Rml::byte>> frames;
	std::vector<int> delays;
	// More frames than max_bytes or max_frames allowed: the ones before are kept.
	bool truncated = false;
};
// 1 when data is a GIF, a PNG with animation chunks or a WebP with the animation flag: it may still have only one frame.
bool ui_is_animated(const unsigned char* data, size_t bytes);
// Its frames, up to max_frames of them and max_bytes of pixels; false with why in error (not when there's only one frame:
// UiAnimation then has that one).
bool ui_decode_animation(const unsigned char* data, size_t bytes, uint64_t max_bytes, size_t max_frames, UiAnimation& out,
	std::string& error);

std::vector<unsigned char> ui_resize_premultiplied(const std::vector<Rml::byte>& rgba, int source_width, int source_height,
	int width, int height);

// A gradient decorator as RmlUi's CompileShader gives it ("linear-gradient", "radial-gradient", "conic-gradient", and
// their repeating forms), for the renderers: evaluated at a draw's texture coordinate, which RmlUi sets to the point in
// the element's box, as RmlUi's GL3 renderer does it (Backends/RmlUi_Renderer_GL3.cpp, shader_frag_gradient).
struct UiGradient {
	enum Kind { LINEAR, RADIAL, CONIC, REPEATING_LINEAR, REPEATING_RADIAL, REPEATING_CONIC };
	static constexpr int MAX_STOPS = 8;
	int kind = LINEAR;
	// Linear: the start and the vector to the end; radial: the centre and 1 / the radii; conic: the centre and the
	// starting angle's unit vector.
	Rml::Vector2f p, v;
	int stops = 0;
	float positions[MAX_STOPS] = {};
	// Premultiplied, 0 to 1.
	float colours[MAX_STOPS][4] = {};
};
// RmlUi's shader name and parameters as a gradient; false (logged once) for any other shader, or none.
bool ui_gradient_compile(const Rml::String& name, const Rml::Dictionary& parameters, UiGradient& gradient);
// The gradient's colour at point, premultiplied, 0 to 1.
void ui_gradient_colour(const UiGradient& gradient, Rml::Vector2f point, float out[4]);
// The two halves of that, for a renderer that works out where a vertex falls along a linear gradient and samples a ramp
// of the colours: the position of point along the gradient (0 at its start, 1 at its end, before repeating), and the
// colour at a position.
float ui_gradient_param(const UiGradient& gradient, Rml::Vector2f point);
void ui_gradient_colour_at(const UiGradient& gradient, float t, float out[4]);

// Whether a path names a drive ("hdd:") or starts with a slash, rather than being under Lumen's folder.
bool ui_path_absolute(const Rml::String& path);

} // namespace lumen
