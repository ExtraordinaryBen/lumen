#pragma once
// RmlUi's renderer on a PC without a GPU: triangles drawn into a 32-bit image in memory, with textures, the scissor
// and transforms, blended as premultiplied alpha, as the console's renderer (src/xbox/render_xsdk.cpp) draws them, and
// anti-aliased as it is: 4 samples a pixel where Xenos puts them, a pixel's colour worked out once at its centre and
// blended into the samples the triangle covers, the pixel the samples' average.
// lumen_host saves the image as a PNG, so what RmlUi lays out can be checked off the console.

#include <RmlUi/Core/RenderInterface.h>

#include <cstdint>
#include <vector>

namespace lumen {

class RenderSoft final : public Rml::RenderInterface {
public:
	RenderSoft(int width, int height);

	// Fills the image with a colour, 0xAARRGGBB.
	void Clear(uint32_t argb);
	bool SavePng(const char* path) const;
	// What was drawn at a pixel, 0xAARRGGBB.
	uint32_t Pixel(int x, int y) const;
	// Draws and textures live now, for checks that nothing leaks.
	size_t Geometries() const { return geometry_count; }
	size_t Textures() const { return texture_count; }

	Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
	void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture) override;
	void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
	Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) override;
	Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override;
	void ReleaseTexture(Rml::TextureHandle texture) override;
	void EnableScissorRegion(bool enable) override;
	void SetScissorRegion(Rml::Rectanglei region) override;
	void SetTransform(const Rml::Matrix4f* transform) override;
	// Gradients (ui_system.h), drawn over the geometry's texture coordinates, and models (ui_model.h).
	Rml::CompiledShaderHandle CompileShader(const Rml::String& name, const Rml::Dictionary& parameters) override;
	void RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
		Rml::TextureHandle texture) override;
	void ReleaseShader(Rml::CompiledShaderHandle shader) override;

	struct Corner;
	struct Texture;

private:
	struct Shader;
	Corner Project(Rml::Vector3f point) const;
	void Triangle(Corner a, Corner b, Corner c, const Texture* texture, bool deep);
	void RenderModel(const struct Model& model, Rml::Vector2f translation, const Texture* texture);
	static constexpr int SAMPLES = 4;
	int width, height;
	// Premultiplied colour as floats, red, green, blue, alpha, SAMPLES a pixel.
	std::vector<float> image;
	// The nearest z drawn of the model under way, SAMPLES a pixel.
	std::vector<float> depth;
	bool scissor_on = false;
	Rml::Rectanglei scissor;
	bool transform_on = false;
	Rml::Matrix4f transform;
	// The gradient the draw under way is shaded with, during RenderShader.
	const struct UiGradient* shading = nullptr;
	size_t geometry_count = 0;
	size_t texture_count = 0;
};

} // namespace lumen
