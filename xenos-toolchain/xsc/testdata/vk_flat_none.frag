#version 450
// vk_flat.frag with neither input flat.
layout(location = 0) in vec4 v_smooth;
layout(location = 1) in vec4 v_flat;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = vec4(v_flat.xy, v_smooth.zw);
}
