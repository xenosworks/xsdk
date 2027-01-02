#version 450
// Two colours, the second if/else setting one of them.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;

void main()
{
	float a = u.x > 0.0 ? u.z : u.y;
	o0 = vec4(a);
	if (a < 0.5)
		o1 = vec4(1.0);
	else
		o1 = vec4(2.0);
}
