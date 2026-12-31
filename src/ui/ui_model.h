#pragma once
// Things in 3D on the page, placed, turned and layered by the stylesheet like any element: RmlUi multiplies nested
// transforms and perspectives without flattening them, so an element's own 3D points can go through them too.
//
// <case>: a game's case behind its cover, which is the case's front: the spine with the title, the other sides and the
// back. A box's sides are flat and never hide each other once those facing away are left out, so it's one
// ordinary 2D mesh, its corners put on the screen here, and works on any renderer, without a depth buffer. <gloss>, over
// the cover, is the light on it.
//
// <model src="x.obj" texture="x.png">: any mesh, which does need one. It's drawn through RmlUi's shader calls: a
// renderer that can takes UI_MODEL_SHADER in its CompileShader, and the others give 0 as for any shader they don't
// know, which is logged and leaves the element empty. Only lumen_host's draws them so far (docs/UI.md, "3D").

#include <RmlUi/Core/Types.h>

#include <array>
#include <string_view>
#include <vector>

namespace lumen {

struct ModelVertex {
	Rml::Vector3f position;
	Rml::Vector3f normal;
	Rml::Vector2f uv;
};

// Triangles; y goes down and z towards the viewer, as RmlUi has them.
struct Model {
	std::vector<ModelVertex> vertices;
	std::vector<int> indices;
	Rml::Colourb colour;
};

// The most vertices a model may have, as the consoles' indices are 16 bits.
constexpr size_t MODEL_MAX_VERTICES = 65535;

// A shader's name in RenderInterface::CompileShader, and its parameter: a const Model* as a void*, which lives as long
// as the shader. RenderShader's texture is the model's, 0 for none; its geometry is only a placeholder.
constexpr const char* UI_MODEL_SHADER = "lumen-model";
constexpr const char* UI_MODEL_PARAMETER = "model";

// Shaders a renderer can have to place and light <case> and <gloss> itself, their meshes then being shared by all and never
// made again; for one that gives 0 for them they're flat meshes, made on the processor as they turn. Drawn in RenderShader
// under the transform and translation set, z included; pieces whose corners go anticlockwise on the screen aren't drawn.
// Both take a const ShaderConstants* as a void*, which lives as long as the shader and is read at each draw.
//
// UI_CASE_SHADER's vertices have x and y as the position, z and the share of the light as the texture coordinate, and as the
// colour the normal (127 for 0, 254 for 1) and, for alpha, the material's number. UI_GLOSS_SHADER's have the place on the
// cover, from 0 to 1, as the position. What they work out is in src/ogxbox/case.vs.cg and gloss.vs.cg.
constexpr const char* UI_CASE_SHADER = "lumen-case";
constexpr const char* UI_GLOSS_SHADER = "lumen-gloss";
constexpr const char* UI_CONSTANTS_PARAMETER = "constants";

struct ShaderConstants {
	size_t count = 0;
	std::array<Rml::Vector4f, 20> values;
};

// The mesh of a Wavefront .obj (v, vt, vn and f; materials aren't read), turned to y down; false when it has none, has
// too many vertices, or a face names one that isn't there.
bool ui_model_read_obj(std::string_view text, Model& model);

// The one light there is, up and to the left in front, as an element's own space has it under its transform.
struct ModelLight {
	explicit ModelLight(const Rml::Matrix4f& transform);
	// How bright a side with this normal is, and how much it glints if it's plastic, from 0 to 1.
	float On(Rml::Vector3f normal) const;
	float Glint(Rml::Vector3f normal) const;
	// How bright a side facing away from it is.
	static constexpr float LEAST = 0.4f;

	// The way to the light, half way from it to the viewer, and the screen's right.
	Rml::Vector3f from, half, right;
};

// <case>, <gloss>, <model> and the properties case-* and spine-color, for pages loaded after; after
// Rml::Initialise.
void ui_model_register();

// Whether cases get soft edges, for a renderer that doesn't smooth what it draws: a strip a pixel wide, fading out, along
// their outline and the cover's. Off unless set.
void ui_model_soften_edges(bool soften);

} // namespace lumen
