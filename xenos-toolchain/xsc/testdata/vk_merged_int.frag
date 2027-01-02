#version 450
// An int an if/else assigns, a constant in its else arm, as a number and as an index.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;
layout(push_constant) uniform Push { vec4 k[4]; };

void main()
{
	int n;
	if (u.x > 0.0)
		n = int(u.z);
	else
		n = 2;
	o = vec4(float(n), float(n * 3 + 1), n == 2 ? 1.0 : 0.0, k[n].x);
}
