#version 450
// atan of any float, not only from -1 to 1, a vec4's lanes and a float's.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;

void main()
{
	o0 = atan(u);
	o1 = vec4(atan(u.x));
	o2 = vec4(atan(u.yz), atan(u.w * 2.0), 1.0);
}
