#version 450
// An int vector in a uniform block, in a vertex shader, whose bits the shader core reads as a float's:
// refused, where it compiled and compared with next to nothing.
layout(location = 0) in vec4 a_position;
layout(set = 0, binding = 0) uniform Block
{
	ivec4 v;
} block;

void main()
{
	gl_Position = any(greaterThan(block.v, ivec4(3))) ? a_position : a_position.wzyx;
}
