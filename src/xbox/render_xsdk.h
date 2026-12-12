#pragma once
// RmlUi's renderer on xsdk's GPU layer: RmlUi's basic rendering (geometry, textures, the scissor), transforms, and
// gradients (rml_gradient.frag); no clip masks, layers or filters, so no box shadows or filters, and a transformed
// element's overflow isn't clipped (docs/RMLUI_TRIAL.md).
//
// Geometry stays in CPU memory, already in the GPU's vertex format, and each draw copies its vertices and indices into
// the frame's slot of a ring in GPU memory: xsdk_gpu_alloc gives 64 KB pages, too coarse for RmlUi's many small
// meshes, and copying a frame's few hundred KB costs far less than a frame. Textures are freed once the GPU has passed
// the last frame that could draw them.

#include <RmlUi/Core/RenderInterface.h>

#include <cstdint>
#include <vector>

#include "xsdk/gpu.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"

#include "ui_system.h"

namespace lumen {

struct RenderXsdkStats {
	size_t textures;
	size_t texture_bytes;
	// The most draws, and ring bytes, a frame has used since the last call.
	uint32_t peak_draws;
	uint32_t peak_bytes;
	// Draws skipped since the start, the frame's slot being full or a mesh having more than 65,535 vertices.
	uint32_t skipped;
};

class RenderXsdk final : public Rml::RenderInterface {
public:
	bool Open(uint32_t width, uint32_t height);
	void Close();
	// After xsdk_gpu_set_target, before RmlUi renders: the frame's slot and the draw state.
	void Begin();
	// After the frame's resolve, with xsdk_gpu_fence's value then.
	void End(uint32_t fence);
	RenderXsdkStats Stats();

	Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
	void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture) override;
	void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
	Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) override;
	Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override;
	void ReleaseTexture(Rml::TextureHandle texture) override;
	void EnableScissorRegion(bool enable) override;
	void SetScissorRegion(Rml::Rectanglei region) override;
	void SetTransform(const Rml::Matrix4f* transform) override;
	// Gradients (ui_system.h), drawn by rml_gradient.frag.
	Rml::CompiledShaderHandle CompileShader(const Rml::String& name, const Rml::Dictionary& parameters) override;
	void RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
		Rml::TextureHandle texture) override;
	void ReleaseShader(Rml::CompiledShaderHandle shader) override;

private:
	struct Texture;
	struct Slot {
		volatile uint32_t* memory = nullptr;
		uint32_t fence = 0;
		bool used = false;
	};
	struct Release {
		Texture* texture;
		uint32_t fence;
		bool fenced;
	};

	void ApplyScissor();
	// Copies the geometry into the frame's slot and draws it with the shaders set; false when it was skipped.
	bool Draw(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation);
	// The texture shader, or the gradient one, set for the draws after.
	void UseGradient(bool gradient);
	void FreeTexture(Texture* texture);
	Rml::TextureHandle GenerateDxt1(const UiImage& image);
	Rml::TextureHandle GenerateArgb(const UiImage& image);

	uint32_t width = 0, height = 0;
	XsdkShader vertex_shader = {};
	XsdkShader pixel_shader = {};
	XsdkShader gradient_shader = {};
	bool gradient_set = false;
	bool shaders_loaded = false;
	XsdkSamplerState sampler = {};
	XsdkBlendState blend = {};
	Texture* white = nullptr;
	Slot slots[3];
	uint32_t slot = 0;
	uint32_t slot_used = 0;
	uint32_t frame_draws = 0;
	bool in_frame = false;
	bool scissor_on = false;
	Rml::Rectanglei scissor;
	Rml::Matrix4f projection;
	// The projection times RmlUi's transform, column by column, as the vertex shader's constants take it.
	float matrix[16] = {};
	std::vector<Release> releases;
	size_t texture_count = 0;
	size_t texture_bytes = 0;
	uint32_t peak_draws = 0;
	uint32_t peak_bytes = 0;
	uint32_t skipped = 0;
};

} // namespace lumen
