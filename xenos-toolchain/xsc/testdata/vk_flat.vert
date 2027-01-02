#version 450
// A corner's value, handed on twice: once to blend and once, a location later, to hold flat (tests/test_flat.c).
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_value;
layout(location = 0) out vec4 v_smooth;
layout(location = 1) flat out vec4 v_flat;

void main()
{
	gl_Position = a_position;
	v_smooth = a_value;
	v_flat = a_value;
}
