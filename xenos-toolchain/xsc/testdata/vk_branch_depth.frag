#version 450
// A second if/else that sets the colour, then gl_FragDepth.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	float a = u.x > 0.0 ? u.z : u.y;
	if (a < 0.5)
		o = vec4(1.0);
	else
		o = vec4(2.0);
	gl_FragDepth = a * 0.125;
}
