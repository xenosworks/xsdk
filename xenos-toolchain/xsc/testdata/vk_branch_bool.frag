#version 450
// A bool an if/else assigns, true in its else arm, that a second one tests.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	bool b;
	if (u.x > 0.0)
		b = u.z > 2.0;
	else
		b = true;
	if (b)
		o = vec4(1.0);
	else
		o = vec4(2.0);
}
