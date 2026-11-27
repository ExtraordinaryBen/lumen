#include "ui_font.h"

#include <RmlUi/Core/CallbackTexture.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/StringUtilities.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

namespace lumen {

namespace {

// Atlases are this wide and grow downwards, doubling, to the most height; glyphs sit a texel apart so linear
// sampling never takes in a neighbour.
constexpr int ATLAS_WIDTH = 512;
constexpr int ATLAS_FIRST_HEIGHT = 64;
constexpr int ATLAS_MAX_HEIGHT = 4096;
constexpr int PADDING = 1;

uint16_t read16(const unsigned char* p)
{
	return (uint16_t)(p[0] << 8 | p[1]);
}

uint32_t read32(const unsigned char* p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// A table of the font at offset font_start, and its length; nullptr when it hasn't one.
const unsigned char* find_table(const std::vector<unsigned char>& data, int font_start, const char* tag, uint32_t& length)
{
	const size_t start = (size_t)font_start;
	if (start + 12 > data.size())
		return nullptr;
	const unsigned count = read16(&data[start + 4]);
	for (unsigned i = 0; i < count; i++) {
		const size_t record = start + 12 + 16 * (size_t)i;
		if (record + 16 > data.size())
			return nullptr;
		if (memcmp(&data[record], tag, 4) != 0)
			continue;
		const uint32_t offset = read32(&data[record + 8]);
		length = read32(&data[record + 12]);
		if ((size_t)offset + length > data.size())
			return nullptr;
		return &data[offset];
	}
	return nullptr;
}

// A name from the font's name table, as Windows' English names hold it in UTF-16; characters outside ASCII become '?'.
Rml::String font_name(const stbtt_fontinfo& info, int name_id)
{
	int length = 0;
	const char* name = stbtt_GetFontNameString(&info, &length, STBTT_PLATFORM_ID_MICROSOFT, STBTT_MS_EID_UNICODE_BMP,
		STBTT_MS_LANG_ENGLISH, name_id);
	Rml::String out;
	for (int i = 0; name && i + 1 < length; i += 2)
		out += name[i] == 0 && (unsigned char)name[i + 1] < 0x80 ? name[i + 1] : '?';
	return out;
}

uint64_t pair_key(Rml::Character a, Rml::Character b)
{
	return (uint64_t)(char32_t)a << 32 | (char32_t)b;
}

} // namespace

struct UiFont {
	std::vector<unsigned char> data;
	stbtt_fontinfo info;
	int start;
	// Lower case, as faces are asked for.
	Rml::String family;
	Rml::Style::FontStyle style;
	Rml::Style::FontWeight weight;
	bool fallback;
};

struct UiGlyph {
	// Where its bitmap sits in the atlas; no bitmap when w or h is 0 (a space).
	int x, y, w, h;
	// The bitmap's top left from the pen on the baseline.
	int left, top;
	int advance;
	// Missing from every font: drawn as nothing.
	bool missing;
	const UiFont* font;
	int index;
};

struct UiFace {
	const UiFont* font;
	// The font, then the fallback fonts, searched in that order for a glyph.
	std::vector<const UiFont*> chain;
	int size;
	Rml::FontMetrics metrics;
	std::unordered_map<char32_t, UiGlyph> glyphs;
	std::unordered_map<uint64_t, int> kerning;
	// One byte of coverage a texel, ATLAS_WIDTH wide.
	std::vector<unsigned char> coverage;
	int height;
	int shelf_x, shelf_y, shelf_h;
	Rml::CallbackTextureSource texture;
	// Glyphs added since the texture was made, which a rebuild takes in.
	bool dirty;
	int version;
};

namespace {

float scale_of(const UiFont* font, int size)
{
	return stbtt_ScaleForMappingEmToPixels(&font->info, (float)size);
}

// Room for a w by h bitmap: the next place on the shelf, a new shelf below, or the atlas grown.
bool place(UiFace& face, int w, int h, int& x, int& y)
{
	if (w + 2 * PADDING > ATLAS_WIDTH)
		return false;
	if (face.shelf_x + w + 2 * PADDING > ATLAS_WIDTH) {
		face.shelf_y += face.shelf_h;
		face.shelf_x = 0;
		face.shelf_h = 0;
	}
	const int needed = face.shelf_y + h + 2 * PADDING;
	if (needed > face.height) {
		int height = face.height;
		while (height < needed)
			height *= 2;
		if (height > ATLAS_MAX_HEIGHT)
			return false;
		face.coverage.resize((size_t)ATLAS_WIDTH * (size_t)height, 0);
		face.height = height;
	}
	x = face.shelf_x + PADDING;
	y = face.shelf_y + PADDING;
	face.shelf_x += w + PADDING;
	face.shelf_h = std::max(face.shelf_h, h + PADDING);
	return true;
}

// The glyph for a character, rasterised on first use; nullptr for control characters and those no font has.
const UiGlyph* glyph_of(UiFace& face, Rml::Character character)
{
	if ((char32_t)character < U' ')
		return nullptr;
	auto found = face.glyphs.find((char32_t)character);
	if (found != face.glyphs.end())
		return found->second.missing ? nullptr : &found->second;

	UiGlyph glyph = {};
	for (const UiFont* font : face.chain) {
		const int index = stbtt_FindGlyphIndex(&font->info, (int)character);
		if (index != 0) {
			glyph.font = font;
			glyph.index = index;
			break;
		}
	}
	if (!glyph.font) {
		glyph.missing = true;
		face.glyphs.emplace((char32_t)character, glyph);
		return nullptr;
	}
	const float scale = scale_of(glyph.font, face.size);
	int advance = 0;
	int bearing = 0;
	stbtt_GetGlyphHMetrics(&glyph.font->info, glyph.index, &advance, &bearing);
	glyph.advance = (int)std::lround(advance * scale);
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	stbtt_GetGlyphBitmapBox(&glyph.font->info, glyph.index, scale, scale, &x0, &y0, &x1, &y1);
	glyph.left = x0;
	glyph.top = y0;
	const int w = x1 - x0;
	const int h = y1 - y0;
	if (w > 0 && h > 0 && place(face, w, h, glyph.x, glyph.y)) {
		glyph.w = w;
		glyph.h = h;
		stbtt_MakeGlyphBitmap(&glyph.font->info, &face.coverage[(size_t)glyph.y * ATLAS_WIDTH + (size_t)glyph.x], w, h,
			ATLAS_WIDTH, scale, scale, glyph.index);
		face.dirty = true;
	}
	return &face.glyphs.emplace((char32_t)character, glyph).first->second;
}

int kerning_of(UiFace& face, Rml::Character prior, const UiGlyph* prior_glyph, Rml::Character character, const UiGlyph* glyph)
{
	if (!prior_glyph || prior_glyph->font != glyph->font)
		return 0;
	const uint64_t key = pair_key(prior, character);
	auto found = face.kerning.find(key);
	if (found != face.kerning.end())
		return found->second;
	const int units = stbtt_GetGlyphKernAdvance(&glyph->font->info, prior_glyph->index, glyph->index);
	const int pixels = (int)std::lround(units * scale_of(glyph->font, face.size));
	face.kerning.emplace(key, pixels);
	return pixels;
}

// A new texture source for the atlas as it is now; RmlUi asks the renderer for the texture when it's first drawn.
void rebuild_texture(UiFace& face)
{
	UiFace* const target = &face;
	face.texture = Rml::CallbackTextureSource([target](const Rml::CallbackTextureInterface& texture_interface) {
		// White, premultiplied by the coverage, as RmlUi's textures are.
		std::vector<Rml::byte> pixels(target->coverage.size() * 4);
		for (size_t i = 0; i < target->coverage.size(); i++) {
			const Rml::byte c = target->coverage[i];
			pixels[4 * i] = pixels[4 * i + 1] = pixels[4 * i + 2] = pixels[4 * i + 3] = c;
		}
		return texture_interface.GenerateTexture(pixels, Rml::Vector2i(ATLAS_WIDTH, target->height));
	});
	face.dirty = false;
	face.version++;
}

bool kerning_on(const Rml::TextShapingContext& context)
{
	return context.font_kerning != Rml::Style::FontKerning::None;
}

} // namespace

UiFontEngine::UiFontEngine() = default;
UiFontEngine::~UiFontEngine() = default;

bool UiFontEngine::LoadFontFace(const Rml::String& file_name, int face_index, bool fallback_face, Rml::Style::FontWeight weight)
{
	return LoadFontFace(file_name, face_index, Rml::String(), Rml::Style::FontStyle::Normal, weight, fallback_face);
}

bool UiFontEngine::LoadFontFace(const Rml::String& file_name, int face_index, const Rml::String& family, Rml::Style::FontStyle style,
	Rml::Style::FontWeight weight, bool fallback_face)
{
	Rml::FileInterface* const files = Rml::GetFileInterface();
	const Rml::FileHandle file = files->Open(file_name);
	if (!file) {
		Rml::Log::Message(Rml::Log::LT_ERROR, "font %s: can't open it", file_name.c_str());
		return false;
	}
	std::vector<unsigned char> data(files->Length(file));
	const size_t read = files->Read(data.data(), data.size(), file);
	files->Close(file);
	if (read != data.size() || data.empty()) {
		Rml::Log::Message(Rml::Log::LT_ERROR, "font %s: can't read it", file_name.c_str());
		return false;
	}
	return AddFont(std::move(data), face_index, family, style, weight, fallback_face, file_name);
}

bool UiFontEngine::LoadFontFace(Rml::Span<const Rml::byte> data, int face_index, const Rml::String& family, Rml::Style::FontStyle style,
	Rml::Style::FontWeight weight, bool fallback_face)
{
	return AddFont(std::vector<unsigned char>(data.begin(), data.end()), face_index, family, style, weight, fallback_face, family);
}

// The family, style and weight come from the font when not given: its typographic family name (or its family name),
// its OS/2 weight class, and italic from its head table's style bits.
bool UiFontEngine::AddFont(std::vector<unsigned char>&& data, int face_index, const Rml::String& family, Rml::Style::FontStyle style,
	Rml::Style::FontWeight weight, bool fallback_face, const Rml::String& name)
{
	auto font = std::make_unique<UiFont>();
	font->data = std::move(data);
	font->start = stbtt_GetFontOffsetForIndex(font->data.data(), face_index);
	if (font->start < 0 || !stbtt_InitFont(&font->info, font->data.data(), font->start)) {
		Rml::Log::Message(Rml::Log::LT_ERROR, "font %s: not a TrueType or OpenType font stb_truetype reads", name.c_str());
		return false;
	}
	font->family = family;
	if (font->family.empty())
		font->family = font_name(font->info, 16);
	if (font->family.empty())
		font->family = font_name(font->info, 1);
	font->family = Rml::StringUtilities::ToLower(font->family);
	font->style = style;
	font->weight = weight;
	uint32_t length = 0;
	if (family.empty()) {
		const unsigned char* head = find_table(font->data, font->start, "head", length);
		if (head && length >= 46 && (read16(head + 44) & 2))
			font->style = Rml::Style::FontStyle::Italic;
	}
	if (font->weight == Rml::Style::FontWeight::Auto) {
		const unsigned char* os2 = find_table(font->data, font->start, "OS/2", length);
		font->weight = os2 && length >= 6 ? (Rml::Style::FontWeight)read16(os2 + 4) : Rml::Style::FontWeight::Normal;
	}
	font->fallback = fallback_face;
	Rml::Log::Message(Rml::Log::LT_INFO, "font %s: family \"%s\", weight %d%s%s", name.c_str(), font->family.c_str(),
		(int)font->weight, font->style == Rml::Style::FontStyle::Italic ? ", italic" : "", fallback_face ? ", fallback" : "");
	fonts.push_back(std::move(font));
	return true;
}

// The family's font nearest the style and weight asked for, at the size, made on first use.
Rml::FontFaceHandle UiFontEngine::GetFontFaceHandle(const Rml::String& family, Rml::Style::FontStyle style, Rml::Style::FontWeight weight,
	int size)
{
	const Rml::String wanted = Rml::StringUtilities::ToLower(family);
	const int wanted_weight = weight == Rml::Style::FontWeight::Auto ? 400 : (int)weight;
	const UiFont* best = nullptr;
	int best_cost = 0;
	for (const auto& font : fonts) {
		if (font->family != wanted)
			continue;
		const int cost = (font->style != style ? 10000 : 0) + std::abs((int)font->weight - wanted_weight);
		if (!best || cost < best_cost) {
			best = font.get();
			best_cost = cost;
		}
	}
	if (!best || size <= 0)
		return 0;
	for (const auto& face : faces)
		if (face->font == best && face->size == size)
			return reinterpret_cast<Rml::FontFaceHandle>(face.get());

	auto face = std::make_unique<UiFace>();
	face->font = best;
	face->chain.push_back(best);
	for (const auto& font : fonts)
		if (font->fallback && font.get() != best)
			face->chain.push_back(font.get());
	face->size = size;
	face->height = ATLAS_FIRST_HEIGHT;
	face->coverage.assign((size_t)ATLAS_WIDTH * ATLAS_FIRST_HEIGHT, 0);

	const float scale = scale_of(best, size);
	int ascent = 0, descent = 0, gap = 0;
	stbtt_GetFontVMetrics(&best->info, &ascent, &descent, &gap);
	Rml::FontMetrics& metrics = face->metrics;
	metrics.size = size;
	metrics.ascent = ascent * scale;
	metrics.descent = -descent * scale;
	metrics.line_spacing = (ascent - descent + gap) * scale;
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	metrics.x_height = stbtt_GetCodepointBox(&best->info, 'x', &x0, &y0, &x1, &y1) ? y1 * scale : 0.5f * size;
	uint32_t length = 0;
	const unsigned char* post = find_table(best->data, best->start, "post", length);
	if (post && length >= 12) {
		metrics.underline_position = -(int16_t)read16(post + 8) * scale;
		metrics.underline_thickness = std::max(1.0f, (int16_t)read16(post + 10) * scale);
	} else {
		metrics.underline_position = 0.1f * size;
		metrics.underline_thickness = std::max(1.0f, size / 16.0f);
	}
	metrics.has_ellipsis = stbtt_FindGlyphIndex(&best->info, 0x2026) != 0;

	// Printable ASCII up front, so the first screen's text needs no rebuild.
	for (char32_t c = U' '; c < 0x7F; c++)
		glyph_of(*face, Rml::Character(c));
	rebuild_texture(*face);
	faces.push_back(std::move(face));
	return reinterpret_cast<Rml::FontFaceHandle>(faces.back().get());
}

Rml::FontEffectsHandle UiFontEngine::PrepareFontEffects(Rml::FontFaceHandle, const Rml::FontEffectList&)
{
	return 0;
}

const Rml::FontMetrics& UiFontEngine::GetFontMetrics(Rml::FontFaceHandle handle)
{
	return reinterpret_cast<UiFace*>(handle)->metrics;
}

int UiFontEngine::GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext& text_shaping_context,
	Rml::Character prior_character)
{
	UiFace& face = *reinterpret_cast<UiFace*>(handle);
	const bool kerning = kerning_on(text_shaping_context);
	const UiGlyph* prior_glyph = kerning ? glyph_of(face, prior_character) : nullptr;
	int width = 0;
	for (auto it = Rml::StringIteratorU8(string); it; ++it) {
		const Rml::Character character = *it;
		const UiGlyph* glyph = glyph_of(face, character);
		if (!glyph)
			continue;
		if (kerning)
			width += kerning_of(face, prior_character, prior_glyph, character, glyph);
		width += glyph->advance + (int)text_shaping_context.letter_spacing;
		prior_character = character;
		prior_glyph = glyph;
	}
	return std::max(width, 0);
}

int UiFontEngine::GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle, Rml::FontEffectsHandle,
	Rml::StringView string, Rml::Vector2f position, Rml::ColourbPremultiplied colour, float,
	const Rml::TextShapingContext& text_shaping_context, Rml::TexturedMeshList& mesh_list)
{
	UiFace& face = *reinterpret_cast<UiFace*>(face_handle);
	// Glyphs first, so a rebuilt atlas holds them all and the coordinates below are for its height.
	for (auto it = Rml::StringIteratorU8(string); it; ++it)
		glyph_of(face, *it);
	if (face.dirty)
		rebuild_texture(face);

	mesh_list.resize(1);
	mesh_list[0].texture = face.texture.GetTexture(render_manager);
	Rml::Mesh& mesh = mesh_list[0].mesh;
	mesh.vertices.reserve(string.size() * 4);
	mesh.indices.reserve(string.size() * 6);
	const Rml::Vector2f atlas_size((float)ATLAS_WIDTH, (float)face.height);
	const bool kerning = kerning_on(text_shaping_context);
	Rml::Character prior = Rml::Character::Null;
	const UiGlyph* prior_glyph = nullptr;
	int pen = 0;
	for (auto it = Rml::StringIteratorU8(string); it; ++it) {
		const Rml::Character character = *it;
		const UiGlyph* glyph = glyph_of(face, character);
		if (!glyph)
			continue;
		if (kerning)
			pen += kerning_of(face, prior, prior_glyph, character, glyph);
		if (glyph->w > 0) {
			const Rml::Vector2f origin = (position + Rml::Vector2f((float)(pen + glyph->left), (float)glyph->top)).Round();
			const Rml::Vector2f size((float)glyph->w, (float)glyph->h);
			const Rml::Vector2f uv0 = Rml::Vector2f((float)glyph->x, (float)glyph->y) / atlas_size;
			const Rml::Vector2f uv1 = Rml::Vector2f((float)(glyph->x + glyph->w), (float)(glyph->y + glyph->h)) / atlas_size;
			Rml::MeshUtilities::GenerateQuad(mesh, origin, size, colour, uv0, uv1);
		}
		pen += glyph->advance + (int)text_shaping_context.letter_spacing;
		prior = character;
		prior_glyph = glyph;
	}
	return std::max(pen, 0);
}

int UiFontEngine::GetVersion(Rml::FontFaceHandle handle)
{
	return reinterpret_cast<UiFace*>(handle)->version;
}

void UiFontEngine::ReleaseFontResources()
{
	faces.clear();
}

void UiFontEngine::Shutdown()
{
	faces.clear();
	fonts.clear();
}

void UiFontEngine::Stats(size_t& face_count, size_t& glyphs, size_t& atlas_bytes) const
{
	face_count = faces.size();
	glyphs = 0;
	atlas_bytes = 0;
	for (const auto& face : faces) {
		glyphs += face->glyphs.size();
		atlas_bytes += face->coverage.size();
	}
}

} // namespace lumen
