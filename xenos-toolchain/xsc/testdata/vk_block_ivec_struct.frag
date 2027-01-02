#version 450
// An int vector out of a push constant's struct, whose bits the shader core reads as a float's:
// refused, where it compiled and compared with next to nothing.
layout(location = 0) flat in ivec3 k;
layout(location = 0) out vec4 o_color;
struct T
{
	vec4 x;
	ivec3 n;
};

layout(push_constant) uniform Push
{
	T t;
} pc;

void main()
{
	o_color = vec4(greaterThan(k, pc.t.n), 1.0);
}
