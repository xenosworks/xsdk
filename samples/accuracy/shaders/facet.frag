#version 450
// The colour of the triangle's first corner, over all of it.
layout(location = 0) flat in vec4 v_place;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = v_place;
}
