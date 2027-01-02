#version 450
// The corners' colour with its channels in the order that makes it green: the code differs, not a constant, so the GPU
// must run the new code to show it.
layout(location = 0) in vec4 v_place;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = vec4(v_place.yxz, 1.0);
}
