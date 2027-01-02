#version 450
// A store into part of the colour after a discard.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	o = u;
	if (u.y > 0.5)
		discard;
	o.x = 5.0;
}
