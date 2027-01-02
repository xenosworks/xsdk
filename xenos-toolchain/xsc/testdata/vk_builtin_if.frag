#version 450
// Writes a built-in xost doesn't know in an if, beside an input.
layout(location = 0) in vec4 a;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = a;
	if (a.x > 0.0)
		gl_SampleMask[0] = 1;
}
