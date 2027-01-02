#version 450
// A local an if/else assigns, one arm setting the colour too.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float a;
	o = vec4(8.0);
	if (u.x > 0.0) {
		a = u.z;
	} else {
		a = u.y;
		o = vec4(9.0);
	}
}
