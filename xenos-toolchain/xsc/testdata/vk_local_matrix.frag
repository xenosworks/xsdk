#version 450
// Local matrices by column and element, a constant one, one an if assigns, and elements of a sum and a product.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;
layout(push_constant) uniform Push
{
	mat4 m;
} pc;

void main()
{
	mat4 m = pc.m;
	o0 = m[1] + vec4(m[2][3]);

	m[1] = a;
	m[2][0] = 9.0;
	o1 = m * b;

	const mat2 k = mat2(1.0, 2.0, 3.0, 4.0);
	o2 = vec4(k[1], (pc.m + pc.m)[1][2], (pc.m * pc.m)[3][0]);

	mat3 n;
	if (a.x > 0.0)
		n = mat3(a.xyz, b.xyz, vec3(1.0));
	else
		n = mat3(2.0);
	o3 = vec4(n * b.xyz, n[1].y);
}
