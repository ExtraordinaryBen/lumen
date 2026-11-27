#pragma once
// RmlUi's font engine on stb_truetype, in place of its FreeType one. Each face (a font file at a size) rasterises
// glyphs into a coverage atlas as they're first measured; the atlas goes to the renderer as a premultiplied white
// texture, rebuilt, with the face's version raised, when new glyphs have been added since it was last made. No font
// effects (text-shadow, glow, outline), and kerning only from the font's kern and GPOS pair tables.

#include <RmlUi/Core/FontEngineInterface.h>

#include <memory>
#include <vector>

namespace lumen {

struct UiFont;
struct UiFace;

class UiFontEngine final : public Rml::FontEngineInterface {
public:
	UiFontEngine();
	~UiFontEngine() override;

	bool LoadFontFace(const Rml::String& file_name, int face_index, bool fallback_face, Rml::Style::FontWeight weight) override;
	bool LoadFontFace(const Rml::String& file_name, int face_index, const Rml::String& family, Rml::Style::FontStyle style,
		Rml::Style::FontWeight weight, bool fallback_face) override;
	bool LoadFontFace(Rml::Span<const Rml::byte> data, int face_index, const Rml::String& family, Rml::Style::FontStyle style,
		Rml::Style::FontWeight weight, bool fallback_face) override;
	Rml::FontFaceHandle GetFontFaceHandle(const Rml::String& family, Rml::Style::FontStyle style, Rml::Style::FontWeight weight,
		int size) override;
	Rml::FontEffectsHandle PrepareFontEffects(Rml::FontFaceHandle handle, const Rml::FontEffectList& font_effects) override;
	const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle handle) override;
	int GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext& text_shaping_context,
		Rml::Character prior_character) override;
	int GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle, Rml::FontEffectsHandle font_effects_handle,
		Rml::StringView string, Rml::Vector2f position, Rml::ColourbPremultiplied colour, float opacity,
		const Rml::TextShapingContext& text_shaping_context, Rml::TexturedMeshList& mesh_list) override;
	int GetVersion(Rml::FontFaceHandle handle) override;
	void ReleaseFontResources() override;
	void Shutdown() override;

	// What the faces made so far hold, for the log: faces, glyphs and atlas bytes.
	void Stats(size_t& faces, size_t& glyphs, size_t& atlas_bytes) const;

private:
	bool AddFont(std::vector<unsigned char>&& data, int face_index, const Rml::String& family, Rml::Style::FontStyle style,
		Rml::Style::FontWeight weight, bool fallback_face, const Rml::String& name);

	std::vector<std::unique_ptr<UiFont>> fonts;
	std::vector<std::unique_ptr<UiFace>> faces;
};

} // namespace lumen
