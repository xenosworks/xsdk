#version 450
// Local arrays by element: a constructor's, stored by element, component and swizzle, in one arm of an if, both and
// neither, of floats, vectors, ints and bools.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;

void main()
{
	vec4 t[2] = vec4[2](a, b);
	o0 = t[1];

	vec4 u[3];
	u[0] = a;
	u[1] = b;
	u[2] = a + b;
	u[1].y = 9.0;
	u[2].xz = b.wy;
	if (a.x > 0.0)
		u[0] = b * 2.0;
	o1 = u[0] + u[1] * 10.0 + u[2] * 100.0;

	vec2 p[2];
	float f[3];
	if (b.x > 0.0) {
		p = vec2[2](a.xy, b.xy);
		f = float[3](1.0, a.w, 3.0);
	} else {
		p = vec2[2](b.zw, a.zw);
		f = float[3](4.0, 5.0, b.w);
	}
	o2 = vec4(p[1], f[1], f[2]);

	int n[2] = int[2](int(a.y), 7);
	bool k[2] = bool[2](a.x > 0.0, b.x > 0.0);
	vec3 q[2] = vec3[2](a.xyz, b.xyz);
	o3 = vec4(float(n[0] + n[1]), k[1] ? 1.0 : 2.0, q[1].z, q[0].y);
}
