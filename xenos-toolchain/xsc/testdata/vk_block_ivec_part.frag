#version 450
// A swizzle of an int vector in a push constant, whose bits the shader core reads as a float's:
// refused, where it compiled and compared with next to nothing.
layout(location = 0) flat in ivec3 k;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push
{
	ivec4 v;
} pc;

void main()
{
	o_color = vec4(equal(k.xy, pc.v.zw), 0.0, 1.0);
}
