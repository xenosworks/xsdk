#version 450
// A scale an if/else assigns, 0 in its else arm.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float t;
	if (u.x > 0.0)
		t = u.y;
	else
		t = 0.0;
	o = u * t + 0.25;
}
