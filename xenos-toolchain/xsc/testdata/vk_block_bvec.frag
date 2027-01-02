#version 450
// A bool vector in a push constant, a uint's, whose bits the shader core reads as a float's:
// refused, where it compiled and compared with next to nothing.
layout(location = 0) flat in ivec3 k;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push
{
	bvec4 v;
} pc;

void main()
{
	o_color = vec4(pc.v);
}
