#version 450
// A local array read at an index only the pixel knows, which xost has no code for.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o0;

void main()
{
	vec4 t[2] = vec4[2](a, b);
	o0 = t[int(a.x)];
}
