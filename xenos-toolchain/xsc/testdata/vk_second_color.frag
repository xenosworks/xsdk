#version 450
// A first colour and a second to blend it by, as Vulkan's and OpenGL's dual source blending takes them.
layout(location = 0, index = 0) out vec4 o_first;
layout(location = 0, index = 1) out vec4 o_second;
layout(push_constant) uniform Push {
	vec4 a;
	vec4 b;
} push;

void main()
{
	o_first = push.a;
	o_second = push.b;
}
