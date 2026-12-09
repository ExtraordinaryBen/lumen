#include "render_soft.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

#include "ui_system.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include "stb_image_write.h"

namespace lumen {

namespace {

struct Geometry {
	std::vector<Rml::Vertex> vertices;
	std::vector<int> indices;
};

struct Texture {
	int width, height;
	// Premultiplied, 0 to 1.
	std::vector<float> rgba;
};

struct Corner {
	float x, y;
	float colour[4];
	float u, v;
};

float edge(const Corner& a, const Corner& b, float x, float y)
{
	return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

// A pixel centre on an edge belongs to one of the two triangles sharing it: the edge counts for the one that runs it
// downwards, or leftwards when level, so translucent quads don't blend twice along their diagonals.
bool owns(const Corner& a, const Corner& b)
{
	const float dy = b.y - a.y;
	return dy > 0 || (dy == 0 && b.x - a.x < 0);
}

// Where the console's 4 samples sit, in pixels from the pixel's centre (xsdk include/xsdk/gpu.h, from 16ths).
constexpr float SAMPLE_X[4] = { -2 / 16.0f, 2 / 16.0f, -6 / 16.0f, 6 / 16.0f };
constexpr float SAMPLE_Y[4] = { -2 / 16.0f, 2 / 16.0f, 6 / 16.0f, -6 / 16.0f };

void sample(const Texture& texture, float u, float v, float out[4])
{
	const float x = u * texture.width - 0.5f;
	const float y = v * texture.height - 0.5f;
	const int x0 = (int)std::floor(x);
	const int y0 = (int)std::floor(y);
	const float fx = x - x0;
	const float fy = y - y0;
	auto texel = [&](int tx, int ty, int c) {
		tx = std::clamp(tx, 0, texture.width - 1);
		ty = std::clamp(ty, 0, texture.height - 1);
		return texture.rgba[((size_t)ty * texture.width + tx) * 4 + c];
	};
	for (int c = 0; c < 4; c++) {
		const float top = texel(x0, y0, c) * (1 - fx) + texel(x0 + 1, y0, c) * fx;
		const float bottom = texel(x0, y0 + 1, c) * (1 - fx) + texel(x0 + 1, y0 + 1, c) * fx;
		out[c] = top * (1 - fy) + bottom * fy;
	}
}

} // namespace

RenderSoft::RenderSoft(int width, int height) :
	width(width), height(height), image((size_t)width * height * SAMPLES * 4, 0.0f)
{
}

void RenderSoft::Clear(uint32_t argb)
{
	const float rgba[4] = { (argb >> 16 & 0xFF) / 255.0f, (argb >> 8 & 0xFF) / 255.0f, (argb & 0xFF) / 255.0f, (argb >> 24) / 255.0f };
	for (size_t i = 0; i < image.size(); i += 4)
		std::copy(rgba, rgba + 4, &image[i]);
}

uint32_t RenderSoft::Pixel(int x, int y) const
{
	const float* samples = &image[((size_t)y * width + x) * SAMPLES * 4];
	float p[4] = {};
	for (int s = 0; s < SAMPLES; s++)
		for (int k = 0; k < 4; k++)
			p[k] += samples[s * 4 + k] / SAMPLES;
	auto byte = [](float f) { return (uint32_t)std::lround(std::clamp(f, 0.0f, 1.0f) * 255.0f); };
	return byte(p[3]) << 24 | byte(p[0]) << 16 | byte(p[1]) << 8 | byte(p[2]);
}

bool RenderSoft::SavePng(const char* path) const
{
	std::vector<unsigned char> bytes((size_t)width * height * 4);
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			const uint32_t argb = Pixel(x, y);
			unsigned char* out = &bytes[((size_t)y * width + x) * 4];
			out[0] = (unsigned char)(argb >> 16);
			out[1] = (unsigned char)(argb >> 8);
			out[2] = (unsigned char)argb;
			out[3] = 255;
		}
	}
	return stbi_write_png(path, width, height, 4, bytes.data(), width * 4) != 0;
}

Rml::CompiledGeometryHandle RenderSoft::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
	auto* geometry = new Geometry{ { vertices.begin(), vertices.end() }, { indices.begin(), indices.end() } };
	geometry_count++;
	return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry);
}

void RenderSoft::ReleaseGeometry(Rml::CompiledGeometryHandle handle)
{
	delete reinterpret_cast<Geometry*>(handle);
	geometry_count--;
}

void RenderSoft::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture_handle)
{
	const Geometry& geometry = *reinterpret_cast<const Geometry*>(handle);
	const Texture* texture = reinterpret_cast<const Texture*>(texture_handle);
	int left = 0, top = 0, right = width, bottom = height;
	if (scissor_on) {
		left = std::max(left, scissor.Left());
		top = std::max(top, scissor.Top());
		right = std::min(right, scissor.Right());
		bottom = std::min(bottom, scissor.Bottom());
	}
	auto corner = [&](int index) {
		const Rml::Vertex& vertex = geometry.vertices[(size_t)index];
		Corner c;
		Rml::Vector2f p = vertex.position + translation;
		if (transform_on) {
			const Rml::Vector4f t = transform * Rml::Vector4f(p.x, p.y, 0, 1);
			p = Rml::Vector2f(t.x / t.w, t.y / t.w);
		}
		c.x = p.x;
		c.y = p.y;
		c.colour[0] = vertex.colour.red / 255.0f;
		c.colour[1] = vertex.colour.green / 255.0f;
		c.colour[2] = vertex.colour.blue / 255.0f;
		c.colour[3] = vertex.colour.alpha / 255.0f;
		c.u = vertex.tex_coord.x;
		c.v = vertex.tex_coord.y;
		return c;
	};
	for (size_t i = 0; i + 2 < geometry.indices.size(); i += 3) {
		Corner a = corner(geometry.indices[i]);
		Corner b = corner(geometry.indices[i + 1]);
		Corner c = corner(geometry.indices[i + 2]);
		float area = edge(a, b, c.x, c.y);
		if (std::fabs(area) < 1e-6f)
			continue;
		if (area < 0) {
			std::swap(b, c);
			area = -area;
		}
		const int x0 = std::max(left, (int)std::floor(std::min({ a.x, b.x, c.x })));
		const int x1 = std::min(right, (int)std::ceil(std::max({ a.x, b.x, c.x })));
		const int y0 = std::max(top, (int)std::floor(std::min({ a.y, b.y, c.y })));
		const int y1 = std::min(bottom, (int)std::ceil(std::max({ a.y, b.y, c.y })));
		const bool own_a = owns(b, c), own_b = owns(c, a), own_c = owns(a, b);
		auto inside = [&](float px, float py) {
			const float wa = edge(b, c, px, py);
			const float wb = edge(c, a, px, py);
			const float wc = edge(a, b, px, py);
			return !(wa < 0 || wb < 0 || wc < 0 || (wa == 0 && !own_a) || (wb == 0 && !own_b) || (wc == 0 && !own_c));
		};
		for (int y = y0; y < y1; y++) {
			for (int x = x0; x < x1; x++) {
				const float px = x + 0.5f, py = y + 0.5f;
				bool covered[SAMPLES];
				bool any = false;
				for (int s = 0; s < SAMPLES; s++)
					any |= covered[s] = inside(px + SAMPLE_X[s], py + SAMPLE_Y[s]);
				if (!any)
					continue;
				// The colour at the centre, as the GPU's pixel shader runs there once for all the pixel's samples.
				const float la = edge(b, c, px, py) / area, lb = edge(c, a, px, py) / area, lc = edge(a, b, px, py) / area;
				float src[4];
				for (int k = 0; k < 4; k++)
					src[k] = a.colour[k] * la + b.colour[k] * lb + c.colour[k] * lc;
				if (texture) {
					float texel[4];
					sample(*texture, a.u * la + b.u * lb + c.u * lc, a.v * la + b.v * lb + c.v * lc, texel);
					for (int k = 0; k < 4; k++)
						src[k] *= texel[k];
				}
				if (shading && shading->stops > 1) {
					float shade[4];
					ui_gradient_colour(*shading, Rml::Vector2f(a.u * la + b.u * lb + c.u * lc, a.v * la + b.v * lb + c.v * lc),
						shade);
					for (int k = 0; k < 4; k++)
						src[k] *= shade[k];
				} else if (shading) {
					for (int k = 0; k < 4; k++)
						src[k] *= shading->colours[0][k];
				}
				float* samples = &image[((size_t)y * width + x) * SAMPLES * 4];
				for (int s = 0; s < SAMPLES; s++) {
					if (!covered[s])
						continue;
					float* dst = &samples[s * 4];
					for (int k = 0; k < 4; k++)
						dst[k] = src[k] + dst[k] * (1 - src[3]);
				}
			}
		}
	}
}

Rml::TextureHandle RenderSoft::LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source)
{
	std::vector<Rml::byte> pixels;
	if (!ui_load_image(source, pixels, texture_dimensions))
		return 0;
	const auto start = std::chrono::steady_clock::now();
	const Rml::TextureHandle texture = GenerateTexture(pixels, texture_dimensions);
	ui_image_uploaded(source, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	return texture;
}

Rml::TextureHandle RenderSoft::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i size)
{
	auto* texture = new Texture{ size.x, size.y, std::vector<float>(source.size()) };
	for (size_t i = 0; i < source.size(); i++)
		texture->rgba[i] = source[i] / 255.0f;
	texture_count++;
	return reinterpret_cast<Rml::TextureHandle>(texture);
}

void RenderSoft::ReleaseTexture(Rml::TextureHandle texture)
{
	delete reinterpret_cast<Texture*>(texture);
	texture_count--;
}

void RenderSoft::EnableScissorRegion(bool enable)
{
	scissor_on = enable;
}

void RenderSoft::SetScissorRegion(Rml::Rectanglei region)
{
	scissor = region;
}

void RenderSoft::SetTransform(const Rml::Matrix4f* matrix)
{
	transform_on = matrix != nullptr;
	if (matrix)
		transform = *matrix;
}

Rml::CompiledShaderHandle RenderSoft::CompileShader(const Rml::String& name, const Rml::Dictionary& parameters)
{
	auto gradient = std::make_unique<UiGradient>();
	if (!ui_gradient_compile(name, parameters, *gradient))
		return 0;
	return reinterpret_cast<Rml::CompiledShaderHandle>(gradient.release());
}

void RenderSoft::RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
	Rml::TextureHandle)
{
	shading = reinterpret_cast<const UiGradient*>(shader);
	RenderGeometry(geometry, translation, 0);
	shading = nullptr;
}

void RenderSoft::ReleaseShader(Rml::CompiledShaderHandle shader)
{
	delete reinterpret_cast<UiGradient*>(shader);
}

} // namespace lumen
