#version 450
// A local an if/else assigns, changed after it.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float a;
	if (u.x > 0.0)
		a = u.z;
	else
		a = u.y;
	a = a * 2.0;
	o = vec4(a, u.yzw);
}
