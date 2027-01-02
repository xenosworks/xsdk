#version 450
// An int vector in a push constant, whose bits the shader core reads as a float's:
// refused, where it compiled and compared with next to nothing.
layout(location = 0) flat in ivec3 k;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push
{
	ivec3 v;
} pc;

void main()
{
	o_color = vec4(greaterThan(k, pc.v), 1.0);
}
