#version 450
// A local array of more vectors than xost takes apart.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o0;

void main()
{
	vec4 t[600];
	t[3] = a;
	t[599] = b;
	o0 = t[3] + t[599];
}
