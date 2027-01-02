#version 450
// Reads a built-in xost doesn't know: refused, where it was interpolator 0.
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = vec4(gl_SampleID > 1 ? 1.0 : 0.25);
}
