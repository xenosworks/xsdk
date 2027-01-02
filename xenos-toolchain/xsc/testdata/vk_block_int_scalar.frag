#version 450
// An int in a push constant used as a number, refused with what to use.
layout(location = 0) flat in ivec3 k;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push
{
	int n;
} pc;

void main()
{
	o_color = vec4(pc.n > 3 ? 1.0 : 0.0);
}
