#version 450
// An array an if/else assigns, constants in each arm.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float a[3];
	if (u.x > 0.0)
		a = float[3](1.0, 2.0, 3.0);
	else
		a = float[3](6.0, 7.0, 8.0);
	o = vec4(a[0], a[1], a[2], 1.0);
}
