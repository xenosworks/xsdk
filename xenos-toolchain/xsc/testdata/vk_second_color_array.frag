#version 450
// A second colour in an array of outputs, which are split into a variable each.
layout(location = 0, index = 1) out vec4 o_second[1];
layout(push_constant) uniform Push {
	vec4 a;
	vec4 b;
} push;

void main()
{
	o_second[0] = push.b;
}
