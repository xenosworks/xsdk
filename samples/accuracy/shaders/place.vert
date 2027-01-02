#version 450
// A corner: where it is on the screen, -1 to 1, and what the pixel shader takes: its place in its half, or a colour.
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_place;
layout(location = 0) out vec4 v_place;

void main()
{
	gl_Position = vec4(a_position, 0.0, 1.0);
	v_place = a_place;
}
