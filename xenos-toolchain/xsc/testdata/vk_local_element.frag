#version 450
// An element of a local array and a member of a local struct, which were one component of the first vector.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;
struct S
{
	vec4 x;
	vec4 y;
};

void main()
{
	vec4 t[2] = vec4[2](a, b);
	o0 = t[1];
	S s = S(a, b);
	o1 = s.y;
	o2 = vec4(t[1].zw, s.y.x, s.x.y);
	S c = a.x > 0.0 ? s : S(b, a);
	o3 = c.y;
}
