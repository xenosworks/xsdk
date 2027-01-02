#version 450
// Both of the glass's colours: what it adds, and what it lets through, in the two places the GPU takes colours from.
layout(location = 0) out vec4 o_first;
layout(location = 1) out vec4 o_second;
layout(push_constant) uniform Push {
	vec4 first;
	vec4 second;
} push;

void main()
{
	o_first = push.first;
	o_second = push.second;
}
