#version 450
// A corner of a strip: where it is on the screen, its place in its half, and its strip's number, handed on as it came.
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_place;
layout(location = 2) in int a_strip;
layout(location = 0) out vec4 v_place;
layout(location = 1) flat out int v_strip;

void main()
{
	gl_Position = vec4(a_position, 0.0, 1.0);
	v_place = a_place;
	v_strip = a_strip;
}
