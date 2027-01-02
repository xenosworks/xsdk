#version 450
// tan of a vec4, each lane its own, and of a float.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;

void main()
{
	o0 = tan(u);
	o1 = vec4(tan(u.x));
}
