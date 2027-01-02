#version 450
// A flat input past locations nothing reads, which take interpolators of their own.
layout(location = 1) in vec4 v_smooth;
layout(location = 4) flat in vec4 v_flat;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = v_smooth * v_flat;
}
