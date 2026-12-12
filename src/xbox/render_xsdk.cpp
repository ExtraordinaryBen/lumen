#include "render_xsdk.h"

#include <RmlUi/Core/Log.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#include "lumen_shaders.h"
#include "ui_system.h"

extern "C" {
#include "lm_platform.h"
}

namespace lumen {

namespace {

// A vertex as the GPU reads it, five words: the position, the colour as 0xAABBGGRR, which XSDK_VERTEX_UBYTE4N reads
// as red, green, blue then alpha (x in the word's low byte, include/xsdk/shader.h), and the texture coordinate.
struct GpuVertex {
	float x, y;
	uint32_t colour;
	float u, v;
};
static_assert(sizeof(GpuVertex) == 20, "five words a vertex");

constexpr uint32_t STRIDE_BYTES = sizeof(GpuVertex);
// Each frame's vertices and indices; a frame of RmlUi is a few hundred KB.
constexpr uint32_t SLOT_BYTES = 2 * 1024 * 1024;
constexpr uint32_t FENCE_TIMEOUT_MS = 1000;
constexpr uint32_t MAX_VERTICES = 65535;
constexpr uint32_t WHITE_SIZE = 4;

// rml.vert's inputs by location: 0 the position, 1 the colour, 2 the texture coordinate.
XsdkVertexElement element(uint32_t usage, uint32_t format, uint32_t offset_bytes)
{
	XsdkVertexElement e = {};
	e.usage = usage;
	e.format = format;
	e.offset_bytes = offset_bytes;
	return e;
}

const XsdkVertexElement layout[] = {
	element(XSDK_USAGE_POSITION, XSDK_VERTEX_FLOAT2, 0),
	element(XSDK_USAGE_COLOR, XSDK_VERTEX_UBYTE4N, 8),
	element(XSDK_USAGE_TEXCOORD, XSDK_VERTEX_FLOAT2, 12),
};

const uint32_t strides[] = { STRIDE_BYTES };

struct Geometry {
	std::vector<GpuVertex> vertices;
	// 16-bit indices, big-endian as the CPU writes them, two to a word, padded to a whole word.
	std::vector<uint32_t> indices;
	uint32_t index_count;
	bool drawable;
};

// Copies words into GPU memory with volatile 32-bit stores, as write-combined memory wants them (xsdk docs/PITFALLS.md).
void copy_words(volatile uint32_t* to, const void* from, uint32_t bytes)
{
	const uint32_t* words = static_cast<const uint32_t*>(from);
	for (uint32_t i = 0; i < bytes / 4; i++)
		to[i] = words[i];
}

} // namespace

struct RenderXsdk::Texture {
	XsdkTexture texture;
	uint32_t bytes;
};

bool RenderXsdk::Open(uint32_t target_width, uint32_t target_height)
{
	width = target_width;
	height = target_height;
	NTSTATUS status = xsdk_shader_load(&vertex_shader, rml_vert.container, rml_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&pixel_shader, rml_frag.container, rml_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&gradient_shader, rml_gradient_frag.container, rml_gradient_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(&vertex_shader, layout, sizeof layout / sizeof layout[0], strides);
	if (!NT_SUCCESS(status)) {
		lm_log("render: loading the shaders failed: 0x%08X", (unsigned)status);
		return false;
	}
	shaders_loaded = true;
	for (Slot& s : slots) {
		s.memory = xsdk_gpu_alloc(SLOT_BYTES);
		if (!s.memory) {
			lm_log("render: xsdk_gpu_alloc of %u bytes failed", (unsigned)SLOT_BYTES);
			return false;
		}
	}
	XsdkSampler sampler_setting = {};
	sampler_setting.mag_filter = XSDK_FILTER_LINEAR;
	sampler_setting.min_filter = XSDK_FILTER_LINEAR;
	sampler_setting.mip_filter = XSDK_FILTER_POINT;
	sampler_setting.address_u = XSDK_ADDRESS_CLAMP;
	sampler_setting.address_v = XSDK_ADDRESS_CLAMP;
	xsdk_texture_sampler_state(&sampler, &sampler_setting);
	// Premultiplied alpha, as RmlUi's colours and textures are.
	XsdkBlend blend_setting = {};
	blend_setting.color_source = XSDK_BLEND_ONE;
	blend_setting.color_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA;
	blend_setting.color_op = XSDK_BLEND_OP_ADD;
	blend_setting.alpha_source = XSDK_BLEND_ONE;
	blend_setting.alpha_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA;
	blend_setting.alpha_op = XSDK_BLEND_OP_ADD;
	blend_setting.write_mask = XSDK_WRITE_ALL;
	xsdk_gpu_blend_state(&blend, &blend_setting);
	const std::vector<Rml::byte> white_texels(WHITE_SIZE * WHITE_SIZE * 4, 0xFF);
	white = reinterpret_cast<Texture*>(GenerateTexture(white_texels, Rml::Vector2i(WHITE_SIZE, WHITE_SIZE)));
	if (!white)
		return false;
	// Pixels to clip space, y down to y up. xsdk takes D3D9's pixel centres, on whole coordinates, where RmlUi's sit
	// half way, so everything moves half a pixel up and left (xsdk docs/scope/57-text-and-ui.md).
	const float w = (float)width, h = (float)height;
	projection = Rml::Matrix4f::FromRows(
		Rml::Vector4f(2.0f / w, 0, 0, -1.0f - 1.0f / w),
		Rml::Vector4f(0, -2.0f / h, 0, 1.0f + 1.0f / h),
		Rml::Vector4f(0, 0, 0, 0),
		Rml::Vector4f(0, 0, 0, 1));
	SetTransform(nullptr);
	return true;
}

void RenderXsdk::Close()
{
	xsdk_gpu_wait(xsdk_gpu_fence(), FENCE_TIMEOUT_MS);
	for (const Release& release : releases)
		FreeTexture(release.texture);
	releases.clear();
	if (white)
		FreeTexture(white);
	white = nullptr;
	for (Slot& s : slots) {
		xsdk_gpu_free(s.memory);
		s = Slot();
	}
	if (shaders_loaded) {
		xsdk_shader_free(&pixel_shader);
		xsdk_shader_free(&vertex_shader);
		shaders_loaded = false;
	}
}

void RenderXsdk::Begin()
{
	// Textures released before a frame the GPU has finished are no longer drawn from.
	auto done = [this](const Release& release) {
		if (!release.fenced || !xsdk_gpu_fence_done(release.fence))
			return false;
		FreeTexture(release.texture);
		return true;
	};
	releases.erase(std::remove_if(releases.begin(), releases.end(), done), releases.end());

	slot = (slot + 1) % 3;
	Slot& s = slots[slot];
	if (s.used) {
		const NTSTATUS status = xsdk_gpu_wait(s.fence, FENCE_TIMEOUT_MS);
		if (!NT_SUCCESS(status))
			lm_log("render: waiting for a frame's slot failed: 0x%08X", (unsigned)status);
	}
	slot_used = 0;
	frame_draws = 0;
	in_frame = true;
	// A resolve leaves no shaders or blending behind, so each frame sets them again.
	xsdk_gpu_set_shaders(&vertex_shader, &pixel_shader);
	xsdk_built_shader_set_literals(&rml_vert);
	xsdk_built_shader_set_literals(&rml_frag);
	gradient_set = false;
	xsdk_gpu_set_blend(&blend);
	scissor_on = false;
	ApplyScissor();
}

void RenderXsdk::End(uint32_t fence)
{
	Slot& s = slots[slot];
	s.fence = fence;
	s.used = true;
	in_frame = false;
	for (Release& release : releases) {
		if (!release.fenced) {
			release.fence = fence;
			release.fenced = true;
		}
	}
	peak_draws = std::max(peak_draws, frame_draws);
	peak_bytes = std::max(peak_bytes, slot_used);
}

RenderXsdkStats RenderXsdk::Stats()
{
	const RenderXsdkStats stats = { texture_count, texture_bytes, peak_draws, peak_bytes, skipped };
	peak_draws = 0;
	peak_bytes = 0;
	return stats;
}

Rml::CompiledGeometryHandle RenderXsdk::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
	auto* geometry = new Geometry();
	geometry->vertices.reserve(vertices.size());
	for (const Rml::Vertex& v : vertices) {
		const uint32_t colour = (uint32_t)v.colour.alpha << 24 | (uint32_t)v.colour.blue << 16 | (uint32_t)v.colour.green << 8 | v.colour.red;
		geometry->vertices.push_back({ v.position.x, v.position.y, colour, v.tex_coord.x, v.tex_coord.y });
	}
	geometry->index_count = (uint32_t)indices.size();
	geometry->drawable = vertices.size() <= MAX_VERTICES;
	geometry->indices.assign((indices.size() + 1) / 2, 0);
	for (size_t i = 0; i < indices.size() && geometry->drawable; i++) {
		const uint32_t index = (uint32_t)indices[i] & 0xFFFF;
		geometry->indices[i / 2] |= i % 2 ? index : index << 16;
	}
	return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry);
}

void RenderXsdk::ReleaseGeometry(Rml::CompiledGeometryHandle handle)
{
	delete reinterpret_cast<Geometry*>(handle);
}

void RenderXsdk::UseGradient(bool gradient)
{
	if (gradient == gradient_set)
		return;
	gradient_set = gradient;
	xsdk_gpu_set_shaders(&vertex_shader, gradient ? &gradient_shader : &pixel_shader);
	xsdk_built_shader_set_literals(&rml_vert);
	xsdk_built_shader_set_literals(gradient ? &rml_gradient_frag : &rml_frag);
}

void RenderXsdk::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture_handle)
{
	UseGradient(false);
	const Texture* texture = texture_handle ? reinterpret_cast<const Texture*>(texture_handle) : white;
	xsdk_gpu_set_texture(RML_FRAG_SAMPLER_0_0, &texture->texture, &sampler);
	Draw(handle, translation);
}

bool RenderXsdk::Draw(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation)
{
	const Geometry& geometry = *reinterpret_cast<const Geometry*>(handle);
	if (geometry.index_count == 0)
		return false;
	const uint32_t vertex_bytes = (uint32_t)geometry.vertices.size() * STRIDE_BYTES;
	const uint32_t index_bytes = (uint32_t)geometry.indices.size() * 4;
	if (!in_frame || !geometry.drawable || slot_used + vertex_bytes + index_bytes > SLOT_BYTES) {
		if (skipped++ == 0)
			lm_log("render: a draw was skipped (%u vertices; %u of the frame's %u bytes used)", (unsigned)geometry.vertices.size(),
				(unsigned)slot_used, (unsigned)SLOT_BYTES);
		return false;
	}
	if (scissor_on && (scissor.Width() <= 0 || scissor.Height() <= 0))
		return false;
	volatile uint32_t* const base = slots[slot].memory;
	volatile uint32_t* const vertices = base + slot_used / 4;
	volatile uint32_t* const indices = vertices + vertex_bytes / 4;
	copy_words(vertices, geometry.vertices.data(), vertex_bytes);
	copy_words(indices, geometry.indices.data(), index_bytes);
	const uint32_t vertices_address = xsdk_gpu_address(base) + slot_used;
	xsdk_gpu_invalidate(vertices_address, vertex_bytes + index_bytes);
	slot_used += vertex_bytes + index_bytes;

	float constants[RML_VERT_PUSH_REGISTERS * 4] = {};
	memcpy(constants, matrix, sizeof matrix);
	constants[16] = translation.x;
	constants[17] = translation.y;
	xsdk_gpu_set_vertex_constants(RML_VERT_PUSH, constants, RML_VERT_PUSH_REGISTERS);
	xsdk_gpu_set_vertices(0, vertices_address, vertex_bytes);
	xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, vertices_address + vertex_bytes, geometry.index_count, false);
	frame_draws++;
	return true;
}

// A gradient as rml_gradient.frag's constants take it: the points, the kind, 8 stops' positions, then their colours,
// the stops past the last far past the end with its colour.
struct GradientConstants {
	float values[RML_GRADIENT_FRAG_PUSH_REGISTERS * 4];
};

Rml::CompiledShaderHandle RenderXsdk::CompileShader(const Rml::String& name, const Rml::Dictionary& parameters)
{
	UiGradient g;
	if (!ui_gradient_compile(name, parameters, g))
		return 0;
	auto* out = new GradientConstants();
	float* v = out->values;
	v[0] = g.p.x;
	v[1] = g.p.y;
	v[2] = g.v.x;
	v[3] = g.v.y;
	v[4] = (float)(g.kind % 3);
	v[5] = g.kind >= UiGradient::REPEATING_LINEAR ? 1.0f : 0.0f;
	v[6] = g.positions[0];
	v[7] = g.positions[g.stops - 1];
	for (int i = 0; i < UiGradient::MAX_STOPS; i++) {
		const int stop = std::min(i, g.stops - 1);
		v[8 + i] = i < g.stops ? g.positions[i] : 1e6f * (float)(i + 1);
		memcpy(&v[16 + i * 4], g.colours[stop], sizeof g.colours[stop]);
	}
	return reinterpret_cast<Rml::CompiledShaderHandle>(out);
}

void RenderXsdk::RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
	Rml::TextureHandle)
{
	UseGradient(true);
	xsdk_gpu_set_pixel_constants(RML_GRADIENT_FRAG_PUSH, reinterpret_cast<const GradientConstants*>(shader)->values,
		RML_GRADIENT_FRAG_PUSH_REGISTERS);
	Draw(geometry, translation);
}

void RenderXsdk::ReleaseShader(Rml::CompiledShaderHandle shader)
{
	delete reinterpret_cast<GradientConstants*>(shader);
}

Rml::TextureHandle RenderXsdk::LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source)
{
	UiImage image;
	if (!ui_load_image_native(source, image))
		return 0;
	texture_dimensions = image.size;
	const auto start = std::chrono::steady_clock::now();
	const Rml::TextureHandle texture = image.dxt1 ? GenerateDxt1(image)
		: image.argb                              ? GenerateArgb(image)
												  : GenerateTexture(image.data, image.size);
	ui_image_uploaded(source, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	return texture;
}

// A cover from the cover cache: DXT1 blocks as a .dds file holds them, little-endian 16-bit words, which the upload
// takes as the CPU holds them.
Rml::TextureHandle RenderXsdk::GenerateDxt1(const UiImage& image)
{
	auto* texture = new Texture();
	const NTSTATUS status =
		xsdk_texture_create(&texture->texture, XSDK_FORMAT_DXT1, (uint32_t)image.size.x, (uint32_t)image.size.y, 1, true);
	if (!NT_SUCCESS(status)) {
		lm_log("render: a %dx%d DXT1 texture failed: 0x%08X", image.size.x, image.size.y, (unsigned)status);
		delete texture;
		return 0;
	}
	std::vector<uint16_t> words(image.data.size() / 2);
	for (size_t i = 0; i < words.size(); i++)
		words[i] = (uint16_t)(image.data[i * 2] | image.data[i * 2 + 1] << 8);
	xsdk_texture_upload(&texture->texture, 0, words.data(), (uint32_t)image.size.x / 4 * 8);
	xsdk_gpu_invalidate(texture->texture.address, texture->texture.size_bytes);
	texture->bytes = texture->texture.size_bytes;
	texture_count++;
	texture_bytes += texture->bytes;
	return reinterpret_cast<Rml::TextureHandle>(texture);
}

// A picture made ready by another thread: its texels as the texture holds them, uploaded as they are.
Rml::TextureHandle RenderXsdk::GenerateArgb(const UiImage& image)
{
	auto* texture = new Texture();
	const NTSTATUS status =
		xsdk_texture_create(&texture->texture, XSDK_FORMAT_A8R8G8B8, (uint32_t)image.size.x, (uint32_t)image.size.y, 1, true);
	if (!NT_SUCCESS(status)) {
		lm_log("render: a %dx%d texture failed: 0x%08X", image.size.x, image.size.y, (unsigned)status);
		delete texture;
		return 0;
	}
	xsdk_texture_upload(&texture->texture, 0, image.data.data(), (uint32_t)image.size.x * 4);
	xsdk_gpu_invalidate(texture->texture.address, texture->texture.size_bytes);
	texture->bytes = texture->texture.size_bytes;
	texture_count++;
	texture_bytes += texture->bytes;
	return reinterpret_cast<Rml::TextureHandle>(texture);
}

// RmlUi's bytes, red, green, blue, alpha, as texels of 0xAARRGGBB, which XSDK_FORMAT_A8R8G8B8 takes as the CPU holds
// them; rows top first, as RmlUi's texture coordinates have them.
Rml::TextureHandle RenderXsdk::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i size)
{
	if (size.x <= 0 || size.y <= 0 || source.size() < (size_t)size.x * (size_t)size.y * 4)
		return 0;
	auto* texture = new Texture();
	const NTSTATUS status = xsdk_texture_create(&texture->texture, XSDK_FORMAT_A8R8G8B8, (uint32_t)size.x, (uint32_t)size.y, 1, true);
	if (!NT_SUCCESS(status)) {
		lm_log("render: a %dx%d texture failed: 0x%08X", size.x, size.y, (unsigned)status);
		delete texture;
		return 0;
	}
	std::vector<uint32_t> texels((size_t)size.x * (size_t)size.y);
	for (size_t i = 0; i < texels.size(); i++) {
		const Rml::byte* p = &source[i * 4];
		texels[i] = (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
	}
	xsdk_texture_upload(&texture->texture, 0, texels.data(), (uint32_t)size.x * 4);
	xsdk_gpu_invalidate(texture->texture.address, texture->texture.size_bytes);
	texture->bytes = texture->texture.size_bytes;
	texture_count++;
	texture_bytes += texture->bytes;
	return reinterpret_cast<Rml::TextureHandle>(texture);
}

void RenderXsdk::ReleaseTexture(Rml::TextureHandle handle)
{
	releases.push_back({ reinterpret_cast<Texture*>(handle), 0, false });
}

void RenderXsdk::FreeTexture(Texture* texture)
{
	texture_count--;
	texture_bytes -= texture->bytes;
	xsdk_texture_free(&texture->texture);
	delete texture;
}

void RenderXsdk::EnableScissorRegion(bool enable)
{
	scissor_on = enable;
	ApplyScissor();
}

void RenderXsdk::SetScissorRegion(Rml::Rectanglei region)
{
	scissor = region;
	ApplyScissor();
}

void RenderXsdk::ApplyScissor()
{
	if (!in_frame)
		return;
	if (!scissor_on) {
		xsdk_gpu_set_scissor(0, 0, width, height);
		return;
	}
	const int left = std::max(0, scissor.Left());
	const int top = std::max(0, scissor.Top());
	const int right = std::min((int)width, scissor.Right());
	const int bottom = std::min((int)height, scissor.Bottom());
	if (right > left && bottom > top)
		xsdk_gpu_set_scissor((uint32_t)left, (uint32_t)top, (uint32_t)(right - left), (uint32_t)(bottom - top));
	else
		scissor = Rml::Rectanglei::FromPositionSize({ 0, 0 }, { 0, 0 });
}

void RenderXsdk::SetTransform(const Rml::Matrix4f* transform)
{
	const Rml::Matrix4f combined = transform ? projection * *transform : projection;
	memcpy(matrix, combined.data(), sizeof matrix);
}

} // namespace lumen
