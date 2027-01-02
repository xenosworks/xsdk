#version 450
// A store into part of the colour after an if/else sets it.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	if (u.x > 0.0)
		o = u;
	else
		o = vec4(2.0);
	o.x = 5.0;
}
