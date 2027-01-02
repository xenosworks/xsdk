#version 450
// An array an if/else assigns, longer than a register.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float a[5];
	if (u.x > 0.0)
		a = float[5](1.0, 2.0, 3.0, 4.0, 5.0);
	else
		a = float[5](6.0, 7.0, 8.0, 9.0, 10.0);
	o = vec4(a[0], a[1], a[2], a[4]);
}
