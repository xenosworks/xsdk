#version 450
// A corner as place.vert gives it, moved by an offset.
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_place;
layout(location = 0) out vec4 v_place;
layout(push_constant) uniform Push { vec4 offset; } pc;

void main()
{
	gl_Position = vec4(a_position + pc.offset.xy, 0.0, 1.0);
	v_place = a_place;
}
