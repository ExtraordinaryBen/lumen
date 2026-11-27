#version 450
// RmlUi's vertices: a position in pixels, a premultiplied colour and a texture coordinate. The matrix takes pixels to
// clip space, after RmlUi's transform when one is set; the offset is the draw's translation, in pixels.
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec2 a_uv;
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_uv;
layout(push_constant) uniform Push { mat4 matrix; vec4 offset; } pc;

void main()
{
	gl_Position = pc.matrix * vec4(a_position + pc.offset.xy, 0.0, 1.0);
	v_color = a_color;
	v_uv = a_uv;
}
