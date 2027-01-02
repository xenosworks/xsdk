#version 450
// Writes a built-in xost doesn't know: refused, where the store was dropped.
layout(location = 0) in vec4 a;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = a;
	gl_SampleMask[0] = 1;
}
