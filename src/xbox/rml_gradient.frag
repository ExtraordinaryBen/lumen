#version 450
// RmlUi's gradients (src/ui/ui_system.h's UiGradient) at the texture coordinate, which RmlUi sets to the point in the
// element's box, times the vertex colour: as RmlUi's GL3 renderer draws them (Backends/RmlUi_Renderer_GL3.cpp), with
// 8 stops written out rather than looped, those past the gradient's last far past its end.
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push {
	// p.xy and v.xy: the start and the vector to the end; the centre and 1 / the radii; the centre and the angle.
	vec4 pv;
	// x: 0 linear, 1 radial, 2 conic; y: 1 when repeating; z and w: the first and last stops' positions.
	vec4 kind;
	vec4 positions[2];
	vec4 colors[8];
} pc;

// atan(y, x) from 0 to pi either way, as xost has no two-argument atan: a polynomial on the octant, within 1e-5.
float angle(float y, float x)
{
	float ax = abs(x);
	float ay = abs(y);
	float a = min(ax, ay) / max(max(ax, ay), 1e-12);
	float s = a * a;
	float octant = ((-0.0464964749 * s + 0.15931422) * s - 0.327622764) * s * a + a;
	float quadrant = ay > ax ? 1.57079633 - octant : octant;
	float half_turn = x < 0.0 ? 3.14159265 - quadrant : quadrant;
	return y < 0.0 ? -half_turn : half_turn;
}

// Each value its own name: xost's unroller takes a local stored once.
void main()
{
	vec2 d = v_uv - pc.pv.xy;
	vec2 v = pc.pv.zw;
	float linear = dot(v, d) / max(dot(v, v), 1e-12);
	float radial = length(v * d);
	vec2 r = vec2(v.x * d.x + v.y * d.y, -v.y * d.x + v.x * d.y);
	float conic = 0.5 + angle(-r.x, r.y) / 6.28318531;
	float t0 = pc.kind.x < 0.5 ? linear : (pc.kind.x < 1.5 ? radial : conic);
	float span = max(pc.kind.w - pc.kind.z, 1e-6);
	float repeated = t0 - span * floor((t0 - pc.kind.z) / span);
	float t = pc.kind.y > 0.5 ? repeated : t0;
	vec4 c1 = mix(pc.colors[0], pc.colors[1], smoothstep(pc.positions[0].x, pc.positions[0].y, t));
	vec4 c2 = mix(c1, pc.colors[2], smoothstep(pc.positions[0].y, pc.positions[0].z, t));
	vec4 c3 = mix(c2, pc.colors[3], smoothstep(pc.positions[0].z, pc.positions[0].w, t));
	vec4 c4 = mix(c3, pc.colors[4], smoothstep(pc.positions[0].w, pc.positions[1].x, t));
	vec4 c5 = mix(c4, pc.colors[5], smoothstep(pc.positions[1].x, pc.positions[1].y, t));
	vec4 c6 = mix(c5, pc.colors[6], smoothstep(pc.positions[1].y, pc.positions[1].z, t));
	vec4 c7 = mix(c6, pc.colors[7], smoothstep(pc.positions[1].z, pc.positions[1].w, t));
	o_color = v_color * c7;
}
