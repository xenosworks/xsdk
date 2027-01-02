#version 450
// Local structs by member: constructed, nested with arrays, copied whole and in part, picked by ?: and an if, given to
// and returned from functions.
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
struct N
{
	float f;
	S s[2];
	vec3 v;
	int n;
};

vec4 second(S s)
{
	return s.y;
}

S swapped(S s)
{
	return S(s.y, s.x);
}

void scale(inout S s, float by)
{
	s.y *= by;
}

void main()
{
	S s = S(a, b);
	o0 = s.y + second(S(b, a)) * 10.0 + swapped(s).x * 100.0;

	N n;
	n.f = a.w;
	n.s[0] = s;
	n.s[1] = swapped(s);
	n.v = b.xyz;
	n.n = 3;
	n.s[1].x.z = 5.0;
	N m = n;
	m.s[0].y = a * a;
	S part = m.s[1];
	o1 = part.x + part.y * 10.0 + m.s[0].y * 100.0;

	S t = a.x > 0.0 ? s : n.s[1];
	if (b.x > 0.0)
		t.x = vec4(m.v, m.f);
	else
		t = swapped(t);
	o2 = t.x + t.y * 10.0;

	scale(part, float(m.n));
	o3 = part.y;
}
