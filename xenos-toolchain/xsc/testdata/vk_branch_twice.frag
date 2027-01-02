#version 450
// Two if/elses that each set the colour.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	if (u.x > 0.0)
		o = vec4(1.0);
	else
		o = vec4(2.0);
	if (u.y > 0.5)
		o = vec4(3.0);
}
