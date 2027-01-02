#version 450
// Red and green from the flat input, blue and alpha from the blended one before it.
layout(location = 0) in vec4 v_smooth;
layout(location = 1) flat in vec4 v_flat;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = vec4(v_flat.xy, v_smooth.zw);
}
