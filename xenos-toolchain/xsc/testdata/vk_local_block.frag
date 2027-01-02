#version 450
// A push constant's arrays and structs copied whole to locals, and an input's array.
struct S
{
	vec4 x;
	vec4 y;
};
layout(location = 0) in vec4 k[2];
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;
layout(push_constant) uniform Push
{
	mat4 m;
	S s[2];
	float f[3];
} pc;

void main()
{
	S s = pc.s[1];
	S all[2] = pc.s;
	o0 = s.y + all[0].y * 10.0;

	float f[3] = pc.f;
	all[1].x = vec4(f[2], f[1], f[0], 1.0);
	o1 = all[1].x + all[1].y;

	vec4 t[2] = k;
	if (t[0].x > 0.0)
		t[1] = pc.s[0].x;
	o2 = t[1];

	vec4 sum = vec4(0.0);
	for (int i = 0; i < 2; i++)
		sum += all[i].y;
	o3 = sum;
}
