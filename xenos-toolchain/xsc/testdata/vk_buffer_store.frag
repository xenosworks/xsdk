#version 450
// A store to a storage buffer, which vanished: refused.
layout(location = 0) in vec4 a;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) buffer Block
{
	vec4 v;
} block;

void main()
{
	o_color = a;
	block.v = a;
}
