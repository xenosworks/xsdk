#version 450
// Local arrays, structs and a matrix in a vertex shader, one copied whole to an output array.
layout(location = 0) in vec4 p;
layout(location = 1) in vec4 q;
layout(location = 0) out vec4 v[3];
layout(push_constant) uniform Push
{
	mat4 m;
} pc;

struct S
{
	vec4 x;
	vec4 y;
};

S make(vec4 x, vec4 y)
{
	S s;
	s.y = y;
	s.x = x;
	return s;
}

void main()
{
	S s = make(p, q);
	mat4 m = pc.m;
	m[3] = s.y;
	vec4 t[3];
	for (int i = 0; i < 3; i++)
		t[i] = s.x * float(i) + s.y;
	if (p.x > 0.0)
		t[1].z = 6.0;
	v = t;
	gl_Position = m * s.x + m[3];
}
