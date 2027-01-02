#version 450
// A local array stored at an index only the pixel knows, where the store was dropped.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o0;

void main()
{
	vec4 t[2] = vec4[2](a, b);
	t[int(a.x)] = b * 2.0;
	o0 = t[0] + t[1];
}
