#version 450
// A return after the colour is set, on a value an if/else assigns.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float a = u.x > 0.0 ? u.z : u.y;
	if (a < 0.5) {
		o = vec4(1.0);
		return;
	}
	o = vec4(a);
}
