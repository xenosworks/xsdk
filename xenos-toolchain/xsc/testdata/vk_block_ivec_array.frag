#version 450
// An int vector out of a push constant's array, whose bits the shader core reads as a float's:
// refused, where it compiled and compared with next to nothing.
layout(location = 0) flat in ivec3 k;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push
{
	ivec4 v[2];
} pc;

void main()
{
	o_color = vec4(greaterThan(k, pc.v[1].xyz), 1.0);
}
