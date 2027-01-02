#version 450
// An if with no else that sets the colour again, on a value another if/else assigns.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float a = u.x > 0.0 ? u.z : u.y;
	o = vec4(2.0);
	if (a < 0.5)
		o = u;
}
