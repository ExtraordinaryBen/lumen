#include "render_sdl.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "ui_system.h"

namespace lumen {

namespace {

struct Geometry {
	std::vector<Rml::Vertex> vertices;
	std::vector<int> indices;
};

} // namespace

RenderSdl::RenderSdl(SDL_Renderer* renderer)
	: renderer(renderer),
	  // ONE, ONE_MINUS_SRC_ALPHA: RmlUi's colours and textures are premultiplied.
	  blend(SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
		  SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD))
{
}

Rml::CompiledGeometryHandle RenderSdl::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
	auto* geometry = new Geometry{ { vertices.begin(), vertices.end() }, { indices.begin(), indices.end() } };
	geometry_count++;
	return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry);
}

void RenderSdl::ReleaseGeometry(Rml::CompiledGeometryHandle handle)
{
	delete reinterpret_cast<Geometry*>(handle);
	geometry_count--;
}

void RenderSdl::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture)
{
	Draw(handle, translation, texture, nullptr);
}

void RenderSdl::Draw(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture,
	const UiGradient* gradient)
{
	const Geometry& geometry = *reinterpret_cast<const Geometry*>(handle);
	if (geometry.indices.empty())
		return;
	if (transform_on && Slanted(geometry.vertices, translation)) {
		DrawSlanted(geometry.vertices, geometry.indices, translation, texture, gradient);
		return;
	}
	vertices.resize(geometry.vertices.size());
	for (size_t i = 0; i < geometry.vertices.size(); i++) {
		const Rml::Vertex& in = geometry.vertices[i];
		Rml::Vector2f p = in.position + translation;
		if (transform_on) {
			const Rml::Vector4f t = transform * Rml::Vector4f(p.x, p.y, 0, 1);
			p = Rml::Vector2f(t.x / t.w, t.y / t.w);
		}
		vertices[i].position = { p.x, p.y };
		vertices[i].color = { in.colour.red / 255.0f, in.colour.green / 255.0f, in.colour.blue / 255.0f, in.colour.alpha / 255.0f };
		if (gradient) {
			float shade[4];
			ui_gradient_colour(*gradient, in.tex_coord, shade);
			vertices[i].color = { vertices[i].color.r * shade[0], vertices[i].color.g * shade[1], vertices[i].color.b * shade[2],
				vertices[i].color.a * shade[3] };
		}
		vertices[i].tex_coord = { in.tex_coord.x, in.tex_coord.y };
	}
	SDL_SetRenderDrawBlendMode(renderer, blend);
	SDL_RenderGeometry(renderer, reinterpret_cast<SDL_Texture*>(texture), vertices.data(), (int)vertices.size(),
		geometry.indices.data(), (int)geometry.indices.size());
}

// Whether some of the vertices are further away than others, under the transform.
bool RenderSdl::Slanted(const std::vector<Rml::Vertex>& in, Rml::Vector2f translation) const
{
	float low = INFINITY, high = -INFINITY;
	for (const Rml::Vertex& v : in) {
		const float w = (transform * Rml::Vector4f(v.position.x + translation.x, v.position.y + translation.y, 0, 1)).w;
		low = std::min(low, w);
		high = std::max(high, w);
	}
	return high - low > 0.001f * high;
}

// SDL's renderer spreads a texture evenly over a triangle on the screen, which bends it when one corner is further away
// than another: each triangle is cut into small ones, near enough even.
void RenderSdl::DrawSlanted(const std::vector<Rml::Vertex>& in, const std::vector<int>& indices, Rml::Vector2f translation,
	Rml::TextureHandle texture, const UiGradient* gradient)
{
	constexpr int CUTS = 8;
	vertices.clear();
	// Vertex (i, j) of the cut triangle, i steps from a to b and j from a to c.
	const auto add = [&](const Rml::Vertex* const corner[3], int i, int j) {
		const float part[3] = { (float)(CUTS - i - j) / CUTS, (float)i / CUTS, (float)j / CUTS };
		Rml::Vector2f at = translation, uv(0, 0);
		float colour[4] = {};
		for (int k = 0; k < 3; k++) {
			at += corner[k]->position * part[k];
			uv += corner[k]->tex_coord * part[k];
			colour[0] += corner[k]->colour.red / 255.0f * part[k];
			colour[1] += corner[k]->colour.green / 255.0f * part[k];
			colour[2] += corner[k]->colour.blue / 255.0f * part[k];
			colour[3] += corner[k]->colour.alpha / 255.0f * part[k];
		}
		if (gradient) {
			float shade[4];
			ui_gradient_colour(*gradient, uv, shade);
			for (int k = 0; k < 4; k++)
				colour[k] *= shade[k];
		}
		const Rml::Vector4f t = transform * Rml::Vector4f(at.x, at.y, 0, 1);
		vertices.push_back({ { t.x / t.w, t.y / t.w }, { colour[0], colour[1], colour[2], colour[3] }, { uv.x, uv.y } });
	};
	for (size_t t = 0; t + 2 < indices.size(); t += 3) {
		const Rml::Vertex* const corner[3] = { &in[(size_t)indices[t]], &in[(size_t)indices[t + 1]], &in[(size_t)indices[t + 2]] };
		for (int i = 0; i < CUTS; i++) {
			for (int j = 0; i + j < CUTS; j++) {
				add(corner, i, j);
				add(corner, i + 1, j);
				add(corner, i, j + 1);
				if (i + j + 2 <= CUTS) {
					add(corner, i + 1, j);
					add(corner, i + 1, j + 1);
					add(corner, i, j + 1);
				}
			}
		}
	}
	SDL_SetRenderDrawBlendMode(renderer, blend);
	SDL_RenderGeometry(renderer, reinterpret_cast<SDL_Texture*>(texture), vertices.data(), (int)vertices.size(), nullptr, 0);
}

Rml::TextureHandle RenderSdl::LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source)
{
	std::vector<Rml::byte> pixels;
	if (!ui_load_image(source, pixels, texture_dimensions))
		return 0;
	const auto start = std::chrono::steady_clock::now();
	const Rml::TextureHandle texture = GenerateTexture(pixels, texture_dimensions);
	ui_image_uploaded(source, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	return texture;
}

Rml::TextureHandle RenderSdl::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i size)
{
	SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, size.x, size.y);
	if (!texture) {
		Rml::Log::Message(Rml::Log::LT_ERROR, "SDL couldn't make a %dx%d texture: %s", size.x, size.y, SDL_GetError());
		return 0;
	}
	SDL_UpdateTexture(texture, nullptr, source.data(), size.x * 4);
	SDL_SetTextureBlendMode(texture, blend);
	SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
	texture_count++;
	return reinterpret_cast<Rml::TextureHandle>(texture);
}

void RenderSdl::ReleaseTexture(Rml::TextureHandle texture)
{
	SDL_DestroyTexture(reinterpret_cast<SDL_Texture*>(texture));
	texture_count--;
}

void RenderSdl::EnableScissorRegion(bool enable)
{
	scissor_on = enable;
	SDL_SetRenderClipRect(renderer, enable ? &scissor : nullptr);
}

void RenderSdl::SetScissorRegion(Rml::Rectanglei region)
{
	scissor = { region.Left(), region.Top(), region.Width(), region.Height() };
	if (scissor_on)
		SDL_SetRenderClipRect(renderer, &scissor);
}

void RenderSdl::SetTransform(const Rml::Matrix4f* matrix)
{
	transform_on = matrix != nullptr;
	if (matrix)
		transform = *matrix;
}

Rml::CompiledShaderHandle RenderSdl::CompileShader(const Rml::String& name, const Rml::Dictionary& parameters)
{
	auto* gradient = new UiGradient();
	if (ui_gradient_compile(name, parameters, *gradient))
		return reinterpret_cast<Rml::CompiledShaderHandle>(gradient);
	delete gradient;
	return 0;
}

void RenderSdl::RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
	Rml::TextureHandle)
{
	Draw(geometry, translation, 0, reinterpret_cast<const UiGradient*>(shader));
}

void RenderSdl::ReleaseShader(Rml::CompiledShaderHandle shader)
{
	delete reinterpret_cast<UiGradient*>(shader);
}

} // namespace lumen
