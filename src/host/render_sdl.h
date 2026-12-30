#pragma once
// RmlUi's renderer on a PC with a window: triangles handed to SDL3's renderer (OpenGL, Vulkan or Direct3D underneath),
// with textures, the scissor and transforms, blended as premultiplied alpha like the console's renderer. Transforms are
// applied to the vertices on the CPU, since SDL's renderer only takes 2D positions.

#include <RmlUi/Core/RenderInterface.h>

#include <SDL3/SDL.h>

#include <vector>

namespace lumen {

class RenderSdl final : public Rml::RenderInterface {
public:
	explicit RenderSdl(SDL_Renderer* renderer);

	// Draws and textures live now, for the check that nothing leaks.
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
	// Gradients (ui_system.h), as each vertex's colour: exact for a two-stop linear gradient over a rectangle, which is
	// what the stylesheet uses; SDL's renderer has no pixel shaders for the rest.
	Rml::CompiledShaderHandle CompileShader(const Rml::String& name, const Rml::Dictionary& parameters) override;
	void RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
		Rml::TextureHandle texture) override;
	void ReleaseShader(Rml::CompiledShaderHandle shader) override;

private:
	void Draw(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture,
		const struct UiGradient* gradient);
	bool Slanted(const std::vector<Rml::Vertex>& vertices, Rml::Vector2f translation) const;
	void DrawSlanted(const std::vector<Rml::Vertex>& vertices, const std::vector<int>& indices, Rml::Vector2f translation,
		Rml::TextureHandle texture, const struct UiGradient* gradient);
	SDL_Renderer* renderer;
	SDL_BlendMode blend;
	bool scissor_on = false;
	SDL_Rect scissor = {};
	bool transform_on = false;
	Rml::Matrix4f transform;
	std::vector<SDL_Vertex> vertices;
	size_t geometry_count = 0;
	size_t texture_count = 0;
};

} // namespace lumen
