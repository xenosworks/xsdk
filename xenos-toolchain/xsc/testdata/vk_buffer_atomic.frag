#version 450
// An atomic operation on a storage buffer, which vanished: refused.
layout(location = 0) in vec4 a;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) buffer Block
{
	uint n;
} block;

void main()
{
	o_color = a;
	atomicAdd(block.n, 1u);
}
