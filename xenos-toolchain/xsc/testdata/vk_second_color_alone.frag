#version 450
// The second colour of vk_second_color.frag without its first.
layout(location = 0, index = 1) out vec4 o_second;
layout(push_constant) uniform Push {
	vec4 a;
	vec4 b;
} push;

void main()
{
	o_second = push.b;
}
