#include "ui_model.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/URL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <tuple>
#include <utility>

extern "C" {
#include "lm_platform.h"
}

namespace lumen {

namespace {

// A flat piece of the case, in the element's space: a corner of it, and its directions right and down from there, as seen
// from outside. The cover is at z 0 and the case goes back from it.
struct Plane {
	Rml::Vector3f origin, right, down;

	Rml::Vector3f Normal() const { return right.CrossProduct(down); }
	Rml::Matrix4f Matrix() const
	{
		return Rml::Matrix4f::FromColumns(Rml::Vector4f(right, 0), Rml::Vector4f(down, 0), Rml::Vector4f(Normal(), 0),
			Rml::Vector4f(origin, 1));
	}
};

// The case's properties, by number, as they're looked up each frame.
struct {
	Rml::PropertyId depth, round, gloss, shadow, shell, paper;
} properties;

bool soft_edges = false;

float length_of(Rml::Element& element, Rml::PropertyId property)
{
	const Rml::Property* value = element.GetProperty(property);
	return value ? element.ResolveLength(value->GetNumericValue()) : 0.0f;
}

Rml::Colourb colour_of(Rml::Element& element, Rml::PropertyId property)
{
	const Rml::Property* value = element.GetProperty(property);
	return value ? value->Get<Rml::Colourb>() : Rml::Colourb();
}

float opacity_of(Rml::Element& element)
{
	return std::clamp(element.GetComputedValues().opacity(), 0.0f, 1.0f);
}

// How far a case's shadow reaches past it, in depths of the case.
constexpr float SHADOW_FADE = 1.6f;

// Whether all of a box, from low to high in an element's own space, is past the same side of the screen: a row of covers
// has more beside the screen than on it, and they needn't be made or drawn. Behind is when some of it is behind the viewer,
// where the sides change places.
enum class Seen { Yes, No, Behind };

Seen seen(Rml::RenderManager& render, const Rml::Matrix4f& place, Rml::Vector3f low, Rml::Vector3f high)
{
	const Rml::Vector2i screen = render.GetViewport();
	bool left = true, right = true, above = true, below = true;
	for (int i = 0; i < 8; i++) {
		const Rml::Vector4f t = place * Rml::Vector4f(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1);
		if (t.w <= 0)
			return Seen::Behind;
		left = left && t.x < 0;
		right = right && t.x > (float)screen.x * t.w;
		above = above && t.y < 0;
		below = below && t.y > (float)screen.y * t.w;
	}
	return left || right || above || below ? Seen::No : Seen::Yes;
}

// What a point of the case is made of. ROUND is SHELL that glints.
enum Material { SHADOW, SHELL, ROUND, PAPER, BACK, MATERIALS };

// How much a point of ROUND glints.
constexpr float GLINT = 0.55f;

// A case of one size in 3D, in the element's space: the shadow, then pieces of four points each, clockwise from the top
// left as seen from outside. In no order that matters but the shadow's first, as pieces facing the viewer never hide each
// other. All cases of the size share one.
class CaseShape {
public:
	struct Point {
		Rml::Vector3f at, normal;
		float part; // of the light on it
		Material material;
	};
	static constexpr size_t SHADOW_POINTS = 16;

	const Rml::RenderManager* const manager;
	const Rml::Vector2f size;
	const float depth, round;
	std::vector<Point> points;
	std::vector<int> shadow; // its triangles
	// Where the pieces' points are, each place once, and each point's place there (the shadow's have none).
	std::vector<Rml::Vector3f> corners;
	std::vector<int> corner_of;
	// Where two pieces meet: for each, its first point and those the edge goes from and to, clockwise round it.
	struct Edge {
		struct Side {
			int piece, from, to;
		} sides[2];
	};
	std::vector<Edge> edges;
	Plane spine;
	// The case as UI_CASE_SHADER takes it, made when first asked for.
	Rml::Geometry geometry;

	static std::shared_ptr<CaseShape> Get(const Rml::RenderManager* manager, Rml::Vector2f size, float depth, float round)
	{
		static std::weak_ptr<CaseShape> last;
		std::shared_ptr<CaseShape> shape = last.lock();
		if (!shape || !shape->Is(manager, size, depth, round)) {
			shape = std::make_shared<CaseShape>(manager, size, depth, round);
			last = shape;
		}
		return shape;
	}

	bool Is(const Rml::RenderManager* its_manager, Rml::Vector2f its_size, float its_depth, float its_round) const
	{
		return manager == its_manager && size == its_size && depth == its_depth && round == its_round;
	}

	CaseShape(const Rml::RenderManager* manager, Rml::Vector2f size, float depth, float round) :
		manager(manager), size(size), depth(depth), round(round)
	{
		AddShadow();
		// The edges round off outside the cover, so the sides start that far out and that far back.
		const float r = round;
		const float w = size.x + r * 2, h = size.y + r * 2, d = depth - r;
		const Rml::Vector3f corner(-r, -r, -r);
		// Each side's corners as shares of the light on it: less towards the back of the case and the shelf.
		AddSide({ corner + Rml::Vector3f(w, 0, -d), { -1, 0, 0 }, { 0, 1, 0 } }, w, h, SHELL, { 0.7f, 0.7f, 0.55f, 0.55f });
		AddSide({ corner + Rml::Vector3f(w, 0, 0), { 0, 0, -1 }, { 0, 1, 0 } }, d, h, SHELL, { 1.1f, 0.7f, 0.5f, 0.85f });
		AddSide({ corner + Rml::Vector3f(0, 0, -d), { 1, 0, 0 }, { 0, 0, 1 } }, w, d, SHELL, { 0.75f, 0.75f, 1.05f, 1.05f });
		AddSide({ corner + Rml::Vector3f(0, h, 0), { 1, 0, 0 }, { 0, 0, -1 } }, w, d, SHELL, { 0.8f, 0.8f, 0.55f, 0.55f });
		spine = { corner + Rml::Vector3f(0, 0, -d), { 0, 0, 1 }, { 0, 1, 0 } };
		AddSide(spine, d, h, PAPER, { 0.75f, 1.05f, 0.85f, 0.55f });
		if (r > 0)
			AddRound();
		// The cover's backing, solid, so a dimmed case darkens towards its background-color rather than letting what's
		// behind it through.
		AddSide({ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } }, size.x, size.y, BACK, { 0, 0, 0, 0 });
		if (soft_edges)
			FindEdges();
	}

	// The geometry for UI_CASE_SHADER, packed as ui_model.h says.
	const Rml::Geometry& Packed(Rml::RenderManager& render)
	{
		if (geometry)
			return geometry;
		Rml::Mesh mesh;
		const auto byte = [](float value) { return (Rml::byte)std::lround(127 + value * 127); };
		for (const Point& p : points)
			mesh.vertices.push_back({ { p.at.x, p.at.y },
				Rml::ColourbPremultiplied(byte(p.normal.x), byte(p.normal.y), byte(p.normal.z), (Rml::byte)p.material), { p.at.z, p.part } });
		// The shadow both ways round, as it's seen from either side and pieces facing away aren't drawn.
		mesh.indices = shadow;
		mesh.indices.insert(mesh.indices.end(), shadow.rbegin(), shadow.rend());
		for (int i = SHADOW_POINTS; i < (int)points.size(); i += 4)
			mesh.indices.insert(mesh.indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 });
		geometry = render.MakeGeometry(std::move(mesh));
		return geometry;
	}

private:
	void AddSide(const Plane& plane, float width, float height, Material material, const std::array<float, 4>& parts)
	{
		const Rml::Vector3f across = plane.right * width, down = plane.down * height, normal = plane.Normal();
		points.push_back({ plane.origin, normal, parts[0], material });
		points.push_back({ plane.origin + across, normal, parts[1], material });
		points.push_back({ plane.origin + across + down, normal, parts[2], material });
		points.push_back({ plane.origin + down, normal, parts[3], material });
	}

	void FindEdges()
	{
		corner_of.assign(points.size(), -1);
		for (size_t i = SHADOW_POINTS; i < points.size(); i++) {
			size_t at = 0;
			while (at < corners.size() && (corners[at] - points[i].at).SquaredMagnitude() > 0.0001f)
				at++;
			if (at == corners.size())
				corners.push_back(points[i].at);
			corner_of[i] = (int)at;
		}
		// The pieces close the shape, so each edge is another piece's, the other way.
		std::map<std::pair<int, int>, Edge::Side> open;
		for (int piece = SHADOW_POINTS; piece < (int)points.size(); piece += 4) {
			for (int i = 0; i < 4; i++) {
				const Edge::Side side = { piece, piece + i, piece + (i + 1) % 4 };
				const auto other = open.find({ corner_of[side.to], corner_of[side.from] });
				if (other != open.end())
					edges.push_back({ { other->second, side } });
				else
					open[{ corner_of[side.from], corner_of[side.to] }] = side;
			}
		}
	}

	// The cover's four edges, each a quarter circle in ROUND_STEPS flat strips, their colours blending from one to the
	// next, with mitred ends.
	void AddRound()
	{
		const float r = round, w = size.x, h = size.y;
		// Clockwise round the cover: where each edge starts and ends, and its way out.
		const struct {
			Rml::Vector3f start, end, along, out;
		} edges[4] = {
			{ { 0, 0, 0 }, { w, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 } },
			{ { w, 0, 0 }, { w, h, 0 }, { 0, 1, 0 }, { 1, 0, 0 } },
			{ { w, h, 0 }, { 0, h, 0 }, { -1, 0, 0 }, { 0, 1, 0 } },
			{ { 0, h, 0 }, { 0, 0, 0 }, { 0, -1, 0 }, { -1, 0, 0 } },
		};
		// The strips' ends round the quarter circle, from the cover.
		constexpr int ROUND_STEPS = 2;
		constexpr float SIN[ROUND_STEPS + 1] = { 0, 0.70710678f, 1 }, COS[ROUND_STEPS + 1] = { 1, 0.70710678f, 0 };
		const Rml::Vector3f front(0, 0, 1);
		for (const auto& edge : edges) {
			for (int step = 0; step < ROUND_STEPS; step++) {
				const auto add = [&](const Rml::Vector3f& corner, float along, int end) {
					// Out from the cover's edge, and back from it.
					const float out = r * SIN[end], back = r * (1 - COS[end]);
					points.push_back({ corner + edge.along * (along * out) + edge.out * out - front * back,
						edge.out * SIN[end] + front * COS[end], 1, ROUND });
				};
				add(edge.start, -1, step + 1);
				add(edge.end, 1, step + 1);
				add(edge.end, 1, step);
				add(edge.start, -1, step);
			}
		}
	}

	// On the shelf: dark under the case, fading out past its sides.
	void AddShadow()
	{
		const float w = size.x, fade = depth * SHADOW_FADE;
		const float xs[4] = { -fade, depth * 0.3f, w - depth * 0.3f, w + fade };
		const float zs[4] = { -depth - fade, -depth * 0.7f, -depth * 0.3f, fade };
		for (int z = 0; z < 4; z++)
			for (int x = 0; x < 4; x++)
				// No normal, as it isn't lit: the part brings the least light there is to 1.
				points.push_back({ { xs[x], size.y, zs[z] }, { 0, 0, 0 }, x % 3 && z % 3 ? 1 / ModelLight::LEAST : 0, SHADOW });
		for (int z = 0; z < 3; z++) {
			for (int x = 0; x < 3; x++) {
				const int i = z * 4 + x;
				// Cut so a corner's fade goes round it, not across.
				if ((x == 0) == (z == 0) || x == 1 || z == 1)
					shadow.insert(shadow.end(), { i, i + 1, i + 5, i, i + 5, i + 4 });
				else
					shadow.insert(shadow.end(), { i, i + 1, i + 4, i + 1, i + 5, i + 4 });
			}
		}
	}
};

// A shader of the renderer's own for an element, asked for once, and what it's drawn with; without it, the element makes
// flat meshes on the processor.
struct OwnShader {
	Rml::CompiledShader shader;
	ShaderConstants constants;
	bool asked = false;

	bool Has(Rml::RenderManager& render, const char* name)
	{
		if (!asked)
			shader = render.CompileShader(name, { { UI_CONSTANTS_PARAMETER, Rml::Variant(static_cast<void*>(&constants)) } });
		asked = true;
		return (bool)shader;
	}
};

class Case final : public Rml::Element {
public:
	explicit Case(const Rml::String& tag) : Rml::Element(tag) {}

	// The soft edges, over the case and its cover, for the <gloss> to call: along the case's outline, and where the plastic
	// meets the cover and the spine's paper, one side's colour fades out over a pixel of the other. For where nothing
	// else smooths them.
	void DrawEdges(Rml::RenderManager& render)
	{
		if (!drawn || !soft_edges)
			return;
		if (!edges || !(edges_for == look)) {
			edges_for = look;
			Rml::Mesh mesh;
			BuildEdges(mesh);
			edges = render.MakeGeometry(std::move(mesh));
		}
		const Rml::Matrix4f before = render.GetState().transform;
		render.SetTransform(nullptr);
		edges.Render(Rml::Vector2f(0.0f));
		render.SetTransform(&before);
	}

protected:
	// Under the cover, which is the front, in one draw but for the title: a draw for each side cost the original Xbox's
	// processor half its frame rate. A renderer with UI_CASE_SHADER places and lights the shape itself; for the others it's a
	// mesh with its corners put on the screen here, kept while the case is still, as plain colours don't need the graphics
	// chip's perspective.
	void OnRender() override
	{
		drawn = false;
		Rml::RenderManager* render = GetRenderManager();
		Look now;
		now.depth = length_of(*this, properties.depth);
		now.size = GetBox().GetSize(Rml::BoxArea::Border);
		if (!render || now.depth <= 0 || now.size.x <= 0 || now.size.y <= 0)
			return;
		const Rml::Matrix4f before = render->GetState().transform;
		const Rml::Vector2f at = GetAbsoluteOffset(Rml::BoxArea::Border);
		now.place = before * Rml::Matrix4f::Translate(at.x, at.y, 0);
		// As far as the shadow goes, which is further than the rounded edges.
		const float fade = now.depth * SHADOW_FADE;
		const Seen sight = seen(*render, now.place, { -fade, -now.depth, -now.depth - fade }, { now.size.x + fade, now.size.y + now.depth, fade });
		if (sight == Seen::No)
			return;
		now.round = std::clamp(length_of(*this, properties.round), 0.0f, now.depth / 2);
		now.shell = colour_of(*this, properties.shell);
		now.paper = colour_of(*this, properties.paper);
		now.shadow = colour_of(*this, properties.shadow);
		now.back = GetComputedValues().background_color();
		now.opacity = opacity_of(*this);
		if (!shape || !shape->Is(render, now.size, now.depth, now.round)) {
			shape = CaseShape::Get(render, now.size, now.depth, now.round);
			body.Release();
		}
		// A shader has no way to leave out a piece that's behind the viewer.
		if (sight == Seen::Yes && own.Has(*render, UI_CASE_SHADER)) {
			look = now;
			body.Release();
			SetConstants();
			render->SetTransform(&look.place);
			shape->Packed(*render).Render(Rml::Vector2f(0.0f), Rml::Texture(), own.shader);
		} else {
			if (!body || !(now == look)) {
				look = now;
				Rml::Mesh mesh;
				Build(mesh);
				body = render->MakeGeometry(std::move(mesh));
			}
			render->SetTransform(nullptr);
			body.Render(Rml::Vector2f(0.0f));
		}
		if (SpineShows())
			DrawTitle(*render, look.place, shape->spine, look.depth - look.round, look.size.y + look.round * 2);
		render->SetTransform(&before);
		drawn = true;
	}

private:
	// All that says how the body looks.
	struct Look {
		Rml::Matrix4f place;
		Rml::Vector2f size;
		float depth = 0, round = 0, opacity = 0;
		Rml::Colourb shell, paper, shadow, back;

		bool operator==(const Look& o) const
		{
			return place == o.place && size == o.size && depth == o.depth && round == o.round && opacity == o.opacity &&
				shell == o.shell && paper == o.paper && shadow == o.shadow && back == o.back;
		}
	};

	// As case.vs.cg has them.
	void SetConstants()
	{
		const ModelLight light(look.place);
		const float dim = 1 - look.opacity;
		const auto rgba = [](Rml::Colourb colour, float scale, float alpha) {
			scale /= 255;
			return Rml::Vector4f(colour.red * scale, colour.green * scale, colour.blue * scale, alpha);
		};
		own.constants.count = 5 + MATERIALS * 3;
		Rml::Vector4f* c = own.constants.values.data();
		c[0] = { 0, 1, 255.0f / 127, -1 };
		c[1] = Rml::Vector4f(light.from, ModelLight::LEAST);
		c[2] = Rml::Vector4f(light.half, 1 - ModelLight::LEAST);
		c[3] = { look.opacity, look.opacity, look.opacity, look.opacity };
		c[4] = { 255, 0.5f, 0, 0 };
		Rml::Vector4f *colour = c + 5, *added = colour + MATERIALS, *glint = added + MATERIALS;
		const float shadow = look.shadow.alpha / 255.0f;
		colour[SHADOW] = rgba(look.shadow, shadow, shadow);
		colour[SHELL] = colour[ROUND] = rgba(look.shell, 1, 0);
		colour[PAPER] = rgba(look.paper, 1, 0);
		colour[BACK] = added[SHADOW] = { 0, 0, 0, 0 };
		added[SHELL] = added[ROUND] = added[PAPER] = rgba(look.back, dim, 1);
		added[BACK] = rgba(look.back, 1, 1);
		for (int i = 0; i < MATERIALS; i++)
			glint[i] = { 0, 0, 0, 0 };
		glint[ROUND] = { GLINT, GLINT, GLINT, 0 };
	}

	// The shape as it's seen now, as an ordinary flat mesh.
	void Build(Rml::Mesh& mesh) const
	{
		const ModelLight light(look.place);
		const std::vector<CaseShape::Point>& points = shape->points;
		mesh.vertices.reserve(points.size());
		mesh.indices.reserve(points.size() * 2);
		if (look.shadow.alpha != 0) {
			const Rml::ColourbPremultiplied dark = look.shadow.ToPremultiplied(look.opacity), none(0, 0, 0, 0);
			bool behind = false;
			for (size_t i = 0; i < CaseShape::SHADOW_POINTS; i++) {
				Rml::Vector2f at(0.0f);
				behind = !ToScreen(points[i].at, at) || behind;
				mesh.vertices.push_back({ at, points[i].part > 0 ? dark : none, { 0, 0 } });
			}
			if (behind)
				mesh.vertices.clear();
			else
				mesh.indices = shape->shadow;
		}
		for (size_t i = CaseShape::SHADOW_POINTS; i < points.size(); i += 4) {
			std::array<Rml::Vector2f, 4> corners;
			if (!Faces(&points[i], corners))
				continue;
			const int first = (int)mesh.vertices.size();
			for (size_t j = 0; j < 4; j++)
				mesh.vertices.push_back({ corners[j], Shade(points[i + j], light), { 0, 0 } });
			mesh.indices.insert(mesh.indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
		}
	}

	void BuildEdges(Rml::Mesh& mesh) const
	{
		// How far a strip starts inside its own side, so no gap shows between them, and how far it goes, in pixels. By the
		// cover, whose picture RmlUi rounds to whole pixels so it can reach past its place, it's solid from further inside.
		constexpr float INSIDE = 0.25f, INSIDE_COVER = 1.25f, OUTSIDE = 1.0f;
		std::array<Rml::Vector2f, 32> at;
		if (shape->corners.size() > at.size())
			return;
		for (size_t i = 0; i < shape->corners.size(); i++)
			if (!ToScreen(shape->corners[i], at[i]))
				return;
		const auto place = [&](int point) { return at[(size_t)shape->corner_of[(size_t)point]]; };
		const auto faces = [&](int piece) {
			const Rml::Vector2f a = place(piece + 2) - place(piece), b = place(piece + 3) - place(piece + 1);
			return a.x * b.y - a.y * b.x > 0;
		};
		// Which of two sides in view fades over the other: plastic over paper, and both over the cover.
		const auto rank = [&](int piece) {
			const Material material = shape->points[(size_t)piece].material;
			return material == BACK ? 0 : material == PAPER ? 1 : 2;
		};
		const ModelLight light(look.place);
		for (const CaseShape::Edge& edge : shape->edges) {
			const CaseShape::Edge::Side *side = &edge.sides[0], *other = &edge.sides[1];
			const bool other_faces = faces(other->piece);
			if (faces(side->piece)) {
				if (other_faces && rank(side->piece) == rank(other->piece))
					continue;
				if (other_faces && rank(side->piece) < rank(other->piece))
					side = other;
			} else if (other_faces) {
				side = other;
			} else {
				continue;
			}
			// The cover's own picture isn't known here; with case-round it never is the outline.
			if (rank(side->piece) == 0)
				continue;
			const CaseShape::Edge::Side& beyond = side == &edge.sides[0] ? edge.sides[1] : edge.sides[0];
			const bool by_cover = rank(beyond.piece) == 0;
			const float inside = by_cover ? 0 : INSIDE;
			const Rml::Vector2f from = place(side->from), to = place(side->to), along = to - from;
			const float length = along.Magnitude();
			if (length < 0.5f)
				continue;
			const Rml::Vector2f out = Rml::Vector2f(along.y, -along.x) / length;
			const Rml::ColourbPremultiplied first = Shade(shape->points[(size_t)side->from], light),
				last = Shade(shape->points[(size_t)side->to], light), none(0, 0, 0, 0);
			const int i = (int)mesh.vertices.size();
			mesh.vertices.push_back({ from + out * OUTSIDE, none, { 0, 0 } });
			mesh.vertices.push_back({ to + out * OUTSIDE, none, { 0, 0 } });
			mesh.vertices.push_back({ to - out * inside, last, { 0, 0 } });
			mesh.vertices.push_back({ from - out * inside, first, { 0, 0 } });
			mesh.indices.insert(mesh.indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 });
			if (by_cover) {
				mesh.vertices.push_back({ to - out * INSIDE_COVER, last, { 0, 0 } });
				mesh.vertices.push_back({ from - out * INSIDE_COVER, first, { 0, 0 } });
				mesh.indices.insert(mesh.indices.end(), { i + 3, i + 2, i + 4, i + 3, i + 4, i + 5 });
			}
		}
	}

	bool ToScreen(Rml::Vector3f point, Rml::Vector2f& out) const
	{
		const Rml::Vector4f t = look.place * Rml::Vector4f(point, 1);
		if (t.w <= 0)
			return false;
		out = Rml::Vector2f(t.x / t.w, t.y / t.w);
		return true;
	}

	// Where a piece's corners are on the screen; false when its back is what would be seen, them going the other way round.
	bool Faces(const CaseShape::Point* piece, std::array<Rml::Vector2f, 4>& out) const
	{
		for (size_t i = 0; i < 4; i++)
			if (!ToScreen(piece[i].at, out[i]))
				return false;
		const Rml::Vector2f a = out[2] - out[0], b = out[3] - out[1];
		return a.x * b.y - a.y * b.x > 0;
	}

	bool SpineShows() const
	{
		std::array<Rml::Vector2f, 4> corners;
		for (size_t i = CaseShape::SHADOW_POINTS; i < shape->points.size(); i += 4)
			if (shape->points[i].material == PAPER)
				return Faces(&shape->points[i], corners);
		return false;
	}

	// A point's colour: the light on it, dimmed with the element.
	Rml::ColourbPremultiplied Shade(const CaseShape::Point& point, const ModelLight& light) const
	{
		if (point.material == BACK)
			return { look.back.red, look.back.green, look.back.blue, 255 };
		const Rml::Colourb colour = point.material == PAPER ? look.paper : look.shell;
		const float lit = light.On(point.normal) * point.part;
		const float white = point.material == ROUND ? GLINT * light.Glint(point.normal) : 0;
		const auto mix = [&](Rml::byte of, Rml::byte back) {
			return (Rml::byte)(std::min(255.0f, of * lit + white * 255) * look.opacity + back * (1 - look.opacity) + 0.5f);
		};
		return { mix(colour.red, look.back.red), mix(colour.green, look.back.green), mix(colour.blue, look.back.blue), 255 };
	}

	// The title down the spine, its letters' tops to the front, cut with "..." where it doesn't fit.
	void DrawTitle(Rml::RenderManager& render, const Rml::Matrix4f& place, const Plane& spine, float width, float height)
	{
		const Rml::FontFaceHandle font = GetFontFaceHandle();
		Rml::FontEngineInterface* fonts = Rml::GetFontEngineInterface();
		if (!font || !fonts)
			return;
		const Rml::FontMetrics& metrics = fonts->GetFontMetrics(font);
		// No text on a spine too thin for it.
		if (metrics.ascent + metrics.descent > width * 1.4f)
			return;
		const auto& computed = GetComputedValues();
		// In sixteenths, so it isn't made again each frame of a fade.
		const float opacity = std::round(look.opacity * 16) / 16;
		const auto now = std::make_tuple(GetAttribute<Rml::String>("title", ""), font, fonts->GetVersion(font), height,
			computed.color().ToPremultiplied(opacity));
		if (!title_made || now != title_for) {
			title_for = now;
			title_made = true;
			title.clear();
			const Rml::String language;
			const Rml::TextShapingContext shaping{ language };
			Rml::String text = std::get<0>(now);
			const float margin = height * 0.06f;
			const float room = height - margin * 2;
			if ((float)fonts->GetStringWidth(font, text, shaping) > room) {
				do {
					// A character, all its bytes.
					while (!text.empty() && ((unsigned char)text.back() & 0xC0) == 0x80)
						text.pop_back();
					if (!text.empty())
						text.pop_back();
				} while (!text.empty() && (float)fonts->GetStringWidth(font, text + "...", shaping) > room);
				text += "...";
			}
			Rml::TexturedMeshList meshes;
			fonts->GenerateString(render, font, 0, text, Rml::Vector2f(margin, 0), std::get<4>(now), 1.0f, shaping, meshes);
			for (Rml::TexturedMesh& mesh : meshes)
				title.push_back({ render.MakeGeometry(std::move(mesh.mesh)), mesh.texture });
		}
		// Right is down the spine, and down is away from the front.
		const float baseline = (width + metrics.ascent - metrics.descent) / 2;
		const Plane line = { spine.origin + spine.right * (width - baseline), spine.down, -spine.right };
		const Rml::Matrix4f to_screen = place * line.Matrix();
		render.SetTransform(&to_screen);
		for (const Line& part : title)
			part.geometry.Render(Rml::Vector2f(0.0f), part.texture);
	}

	struct Line {
		Rml::Geometry geometry;
		Rml::Texture texture;
	};
	Look look;
	OwnShader own;
	std::shared_ptr<CaseShape> shape;
	Rml::Geometry body;
	// Whether it was drawn this frame; the soft edges, and what they were made for.
	bool drawn = false;
	Rml::Geometry edges;
	Look edges_for;
	std::vector<Line> title;
	bool title_made = false;
	// The title, font, the font's version, the spine's height and the colour it was made for.
	std::tuple<Rml::String, Rml::FontFaceHandle, int, float, Rml::ColourbPremultiplied> title_for;
};

// <gloss>: the light on the cover, over it: a little shade as it turns from the light, and a sheen that crosses it as it
// turns. One see-through layer has both. It goes by the <case> it's beside.
class Gloss final : public Rml::Element {
public:
	explicit Gloss(const Rml::String& tag) : Rml::Element(tag) {}

protected:
	void OnRender() override
	{
		Rml::RenderManager* render = GetRenderManager();
		Rml::Element* box = GetParentNode() ? GetParentNode()->GetFirstChild() : nullptr;
		if (!render || !box || box->GetTagName() != "case" || box->GetComputedValues().display() == Rml::Style::Display::None ||
			length_of(*box, properties.depth) <= 0)
			return;
		DrawLight(*render, *box);
		static_cast<Case*>(box)->DrawEdges(*render);
	}

private:
	void DrawLight(Rml::RenderManager& manager, Rml::Element& case_box)
	{
		Rml::RenderManager* render = &manager;
		Rml::Element* box = &case_box;
		const Rml::Property* property = box->GetProperty(properties.gloss);
		const float gloss = property ? std::clamp(property->Get<float>(), 0.0f, 1.0f) : 0.0f;
		const Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Border);
		if (gloss <= 0 || size.x <= 0 || size.y <= 0)
			return;
		const Rml::Matrix4f& place = render->GetState().transform;
		const Rml::Vector2f at = GetAbsoluteOffset(Rml::BoxArea::Border);
		const Seen sight = seen(*render, place, { at.x, at.y, 0 }, { at.x + size.x, at.y + size.y, 0 });
		if (sight == Seen::No)
			return;
		const ModelLight lit(place);
		if (sight == Seen::Yes && own.Has(*render, UI_GLOSS_SHADER)) {
			geometry.Release();
			// As gloss.vs.cg has them, with the same sums as below.
			own.constants.count = 4;
			Rml::Vector4f* c = own.constants.values.data();
			c[0] = { 0, 1, 0, 0 };
			c[1] = { size.x, size.y, 0, 0 };
			c[2] = { 0.5f / SHEEN_WIDTH, 0.5f * SHEEN_LEAN / SHEEN_WIDTH, 0.5f * SheenFrom(lit.right.z) / SHEEN_WIDTH, gloss * opacity_of(*box) };
			c[3] = { (1 - lit.On({ 0, 0, 1 })) * SHADE_TURNED, SHADE_BELOW, 0, 0 };
			if (!grid)
				grid = Grid(*render);
			grid->Render(at, Rml::Texture(), own.shader);
			return;
		}
		// To the nearest hundredth, so one that's still isn't made again.
		const auto rounded = [](float value) { return std::round(value * 100) / 100; };
		const float side = rounded(lit.right.z);
		const float light = rounded(lit.On({ 0, 0, 1 })), opacity = rounded(opacity_of(*box));
		const std::array<float, 6> now = { size.x, size.y, side, light, opacity, gloss };
		if (!geometry || now != made_for) {
			made_for = now;
			Rml::Mesh mesh;
			for (int y = 0; y <= ROWS; y++) {
				for (int x = 0; x <= COLUMNS; x++) {
					const float u = (float)x / COLUMNS, v = (float)y / ROWS;
					// The sheen leans, and moves right as the cover turns that way.
					const float from = (u + v * SHEEN_LEAN + SheenFrom(side)) / SHEEN_WIDTH;
					const float near = std::max(0.0f, 1 - from * from / 4);
					const float sheen = gloss * opacity * near * near;
					const float shade = std::clamp((1 - light) * SHADE_TURNED + v * SHADE_BELOW, 0.0f, 1.0f);
					const auto white = (Rml::byte)(sheen * 255 + 0.5f);
					mesh.vertices.push_back({ { u * size.x, v * size.y },
						Rml::ColourbPremultiplied(white, white, white, (Rml::byte)(std::min(1.0f, sheen + shade) * 255 + 0.5f)), { 0, 0 } });
				}
			}
			AddGrid(mesh);
			geometry = render->MakeGeometry(std::move(mesh));
		}
		geometry.Render(at);
	}

	static constexpr int COLUMNS = 14, ROWS = 2;
	// In widths of the cover: how much further left the sheen is at the bottom, and its own width.
	static constexpr float SHEEN_LEAN = 0.3f, SHEEN_WIDTH = 0.13f;
	// The shade when it's turned right away from the light, and what there is of it at the bottom besides.
	static constexpr float SHADE_TURNED = 0.3f, SHADE_BELOW = 0.06f;

	static float SheenFrom(float side) { return -0.25f - side * 1.3f; }

	static void AddGrid(Rml::Mesh& mesh)
	{
		for (int y = 0; y < ROWS; y++) {
			for (int x = 0; x < COLUMNS; x++) {
				const int i = y * (COLUMNS + 1) + x, below = i + COLUMNS + 1;
				mesh.indices.insert(mesh.indices.end(), { i, i + 1, below + 1, i, below + 1, below });
			}
		}
	}

	// The grid for UI_GLOSS_SHADER, from 0 to 1 each way, which all share.
	static std::shared_ptr<Rml::Geometry> Grid(Rml::RenderManager& render)
	{
		static std::weak_ptr<Rml::Geometry> last;
		static const Rml::RenderManager* made_by = nullptr;
		std::shared_ptr<Rml::Geometry> shared = last.lock();
		if (!shared || made_by != &render) {
			Rml::Mesh mesh;
			for (int y = 0; y <= ROWS; y++)
				for (int x = 0; x <= COLUMNS; x++)
					mesh.vertices.push_back({ { (float)x / COLUMNS, (float)y / ROWS }, Rml::ColourbPremultiplied(255, 255, 255, 255), { 0, 0 } });
			AddGrid(mesh);
			shared = std::make_shared<Rml::Geometry>(render.MakeGeometry(std::move(mesh)));
			last = shared;
			made_by = &render;
		}
		return shared;
	}

	OwnShader own;
	std::shared_ptr<Rml::Geometry> grid;
	Rml::Geometry geometry;
	// The size, how far it's turned, its light, opacity and gloss.
	std::array<float, 6> made_for = {};
};

class ModelElement final : public Rml::Element {
public:
	explicit ModelElement(const Rml::String& tag) : Rml::Element(tag) {}

protected:
	void OnAttributeChange(const Rml::ElementAttributes& changed) override
	{
		Rml::Element::OnAttributeChange(changed);
		if (changed.count("src") || changed.count("texture"))
			loaded = false;
	}

	void OnRender() override
	{
		Rml::RenderManager* render = GetRenderManager();
		if (!render)
			return;
		if (!loaded)
			Load(*render);
		const Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Content);
		if (mesh.indices.empty() || size.x <= 0 || size.y <= 0)
			return;
		const Rml::Colourb colour = GetComputedValues().color();
		if (!shader || size != fitted_to || colour != fitted.colour) {
			shader.Release();
			Fit(size, colour);
			shader = render->CompileShader(UI_MODEL_SHADER, { { UI_MODEL_PARAMETER, Rml::Variant(static_cast<void*>(&fitted)) } });
			if (!shader) {
				lm_log("ui: this renderer doesn't draw models yet, so %s isn't shown", GetAttribute<Rml::String>("src", "").c_str());
				mesh = Model();
				return;
			}
			Rml::Mesh quad;
			Rml::MeshUtilities::GenerateQuad(quad, Rml::Vector2f(0.0f), size, Rml::ColourbPremultiplied(255, 255, 255, 255));
			geometry = render->MakeGeometry(std::move(quad));
		}
		geometry.Render(GetAbsoluteOffset(Rml::BoxArea::Content), texture, shader);
	}

private:
	Rml::String Path(const Rml::String& source)
	{
		Rml::String file;
		Rml::GetSystemInterface()->JoinPath(file, GetOwnerDocument() ? Rml::URL(GetOwnerDocument()->GetSourceURL()).GetPath() : "", source);
		return file;
	}

	void Load(Rml::RenderManager& render)
	{
		loaded = true;
		shader.Release();
		mesh = Model();
		texture = Rml::Texture();
		const Rml::String source = GetAttribute<Rml::String>("src", "");
		if (source.empty())
			return;
		Rml::String text;
		if (!Rml::GetFileInterface()->LoadFile(Path(source), text) || !ui_model_read_obj(text, mesh)) {
			lm_log("ui: %s isn't a model Lumen can show", source.c_str());
			mesh = Model();
			return;
		}
		const Rml::String image = GetAttribute<Rml::String>("texture", "");
		if (!image.empty())
			texture = render.LoadTexture(Path(image));
	}

	// The mesh in the middle of the element, as large as fits it however it's turned.
	void Fit(Rml::Vector2f size, Rml::Colourb colour)
	{
		Rml::Vector3f low = mesh.vertices[0].position, high = low;
		for (const ModelVertex& v : mesh.vertices) {
			for (int i = 0; i < 3; i++) {
				low[i] = std::min(low[i], v.position[i]);
				high[i] = std::max(high[i], v.position[i]);
			}
		}
		const Rml::Vector3f middle = (low + high) * 0.5f;
		float radius = 0;
		for (const ModelVertex& v : mesh.vertices)
			radius = std::max(radius, (v.position - middle).Magnitude());
		const float scale = radius > 0 ? std::min(size.x, size.y) / 2 / radius : 1.0f;
		fitted = mesh;
		fitted.colour = colour;
		for (ModelVertex& v : fitted.vertices)
			v.position = (v.position - middle) * scale + Rml::Vector3f(size.x / 2, size.y / 2, 0);
		fitted_to = size;
	}

	bool loaded = false;
	// As read, and as the shader has it: fitted to the element.
	Model mesh, fitted;
	Rml::Vector2f fitted_to;
	Rml::Texture texture;
	Rml::Geometry geometry;
	Rml::CompiledShader shader;
};

// The next word of a line, past the spaces before it; empty at the line's end.
std::string_view word(std::string_view& line)
{
	const size_t start = line.find_first_not_of(" \t\r");
	if (start == std::string_view::npos)
		return line = {};
	line.remove_prefix(start);
	const std::string_view out = line.substr(0, line.find_first_of(" \t\r"));
	line.remove_prefix(out.size());
	return out;
}

float number(std::string_view& line)
{
	const float value = strtof(std::string(word(line)).c_str(), nullptr);
	return std::isfinite(value) ? value : 0.0f;
}

} // namespace

bool ui_model_read_obj(std::string_view text, Model& model)
{
	std::vector<Rml::Vector3f> positions, normals;
	std::vector<Rml::Vector2f> uvs;
	// A corner's position, texture point and normal, and the vertex made for it.
	std::map<std::tuple<long, long, long>, int> made;
	model.vertices.clear();
	model.indices.clear();
	while (!text.empty()) {
		const size_t end = std::min(text.find('\n'), text.size());
		std::string_view line = text.substr(0, end);
		text.remove_prefix(std::min(end + 1, text.size()));
		const std::string_view kind = word(line);
		if (kind == "v" || kind == "vn") {
			const float x = number(line), y = number(line), z = number(line);
			(kind == "v" ? positions : normals).push_back({ x, -y, z });
		} else if (kind == "vt") {
			const float u = number(line), v = number(line);
			uvs.push_back({ u, 1 - v });
		} else if (kind == "f") {
			std::vector<int> face;
			bool lit = true;
			for (std::string_view corner = word(line); !corner.empty(); corner = word(line)) {
				// position[/[texture][/normal]], from 1, or back from the latest when negative.
				long part[3] = { 0, 0, 0 };
				const size_t counts[3] = { positions.size(), uvs.size(), normals.size() };
				for (int i = 0; i < 3 && !corner.empty(); i++) {
					const size_t slash = std::min(corner.find('/'), corner.size());
					const long value = strtol(std::string(corner.substr(0, slash)).c_str(), nullptr, 10);
					part[i] = value < 0 ? (long)counts[i] + 1 + value : value;
					if (part[i] < 0 || part[i] > (long)counts[i] || (value < 0 && part[i] == 0))
						return false;
					corner.remove_prefix(std::min(slash + 1, corner.size()));
				}
				if (part[0] == 0)
					return false;
				lit = lit && part[2] != 0;
				// Without a normal, a vertex of its own for each face, so its sides are flat.
				const auto key = std::make_tuple(part[0], part[1], part[2]);
				const auto known = part[2] ? made.find(key) : made.end();
				if (known != made.end()) {
					face.push_back(known->second);
					continue;
				}
				if (model.vertices.size() >= MODEL_MAX_VERTICES)
					return false;
				const int index = (int)model.vertices.size();
				model.vertices.push_back({ positions[(size_t)part[0] - 1],
					part[2] ? normals[(size_t)part[2] - 1].Normalise() : Rml::Vector3f(0, 0, 0),
					part[1] ? uvs[(size_t)part[1] - 1] : Rml::Vector2f(0, 0) });
				if (part[2])
					made[key] = index;
				face.push_back(index);
			}
			if (face.size() < 3)
				continue;
			if (!lit) {
				const Rml::Vector3f a = model.vertices[(size_t)face[0]].position;
				Rml::Vector3f normal(0, 0, 0);
				for (size_t i = 2; i < face.size(); i++)
					normal += (model.vertices[(size_t)face[i]].position - a).CrossProduct(model.vertices[(size_t)face[i - 1]].position - a);
				for (const int index : face)
					if (model.vertices[(size_t)index].normal == Rml::Vector3f(0, 0, 0))
						model.vertices[(size_t)index].normal = normal.Normalise();
			}
			for (size_t i = 2; i < face.size(); i++)
				model.indices.insert(model.indices.end(), { face[0], face[i - 1], face[i] });
		}
	}
	return !model.indices.empty();
}

ModelLight::ModelLight(const Rml::Matrix4f& transform)
{
	// Up, to the left and in front; its length is 1. And half way between that and the viewer.
	const Rml::Vector3f light(-0.36f, -0.48f, 0.8f), between(-0.19f, -0.253f, 0.949f);
	Rml::Vector4f axes[3];
	for (int i = 0; i < 3; i++)
		axes[i] = transform * Rml::Vector4f(i == 0, i == 1, i == 2, 0);
	// A perspective seen from a point (x, y) of the page adds x and y times w to a direction, which isn't it turning. Without
	// that, how directions' x and y go is at right angles to how w does, as w goes with depth: so x and y follow.
	Rml::Vector2f eye(0, 0);
	float w = 0;
	for (const Rml::Vector4f& axis : axes) {
		eye += Rml::Vector2f(axis.x, axis.y) * axis.w;
		w += axis.w * axis.w;
	}
	if (w > 1e-12f)
		eye = eye / w;
	for (int i = 0; i < 3; i++) {
		const Rml::Vector3f axis =
			Rml::Vector3f(axes[i].x - (w > 1e-12f ? eye.x * axes[i].w : 0), axes[i].y - (w > 1e-12f ? eye.y * axes[i].w : 0), axes[i].z).Normalise();
		from[i] = axis.DotProduct(light);
		half[i] = axis.DotProduct(between);
		right[i] = axis.x;
	}
}

float ModelLight::On(Rml::Vector3f normal) const
{
	return LEAST + (1 - LEAST) * std::max(0.0f, normal.DotProduct(from));
}

float ModelLight::Glint(Rml::Vector3f normal) const
{
	// The 16th power of how near the normal is to half way.
	float x = std::max(0.0f, normal.DotProduct(half));
	for (int i = 0; i < 4; i++)
		x *= x;
	return x;
}

void ui_model_soften_edges(bool soften)
{
	soft_edges = soften;
}

void ui_model_register()
{
	static Rml::ElementInstancerGeneric<Case> case_instancer;
	Rml::Factory::RegisterElementInstancer("case", &case_instancer);
	static Rml::ElementInstancerGeneric<Gloss> gloss_instancer;
	Rml::Factory::RegisterElementInstancer("gloss", &gloss_instancer);
	static Rml::ElementInstancerGeneric<ModelElement> model_instancer;
	Rml::Factory::RegisterElementInstancer("model", &model_instancer);
	properties.depth = Rml::StyleSheetSpecification::RegisterProperty("case-depth", "0px", false, false).AddParser("length").GetId();
	properties.round = Rml::StyleSheetSpecification::RegisterProperty("case-round", "0px", false, false).AddParser("length").GetId();
	properties.gloss = Rml::StyleSheetSpecification::RegisterProperty("case-gloss", "0", false, false).AddParser("number").GetId();
	properties.shadow = Rml::StyleSheetSpecification::RegisterProperty("case-shadow", "#00000000", false, false).AddParser("color").GetId();
	properties.shell = Rml::StyleSheetSpecification::RegisterProperty("case-color", "#808080", false, false).AddParser("color").GetId();
	properties.paper = Rml::StyleSheetSpecification::RegisterProperty("spine-color", "#e0e0e0", false, false).AddParser("color").GetId();
}

} // namespace lumen
