#version 450
// A mix's weight an if/else assigns, 1 in its else arm.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float t;
	if (u.x > 0.0)
		t = u.y;
	else
		t = 1.0;
	o = mix(u, u.wzyx, t);
}
