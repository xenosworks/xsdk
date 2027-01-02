#version 450
// Local arrays and structs at an index an unrolled loop works out, and a struct a hardware loop carries.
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
layout(location = 2) flat in int count;

void main()
{
	vec4 t[4];
	for (int i = 0; i < 4; i++)
		t[i] = a * float(i) + b;
	o0 = t[3] + t[1] * 10.0;

	S s[2] = S[2](S(a, b), S(b, a));
	vec4 sum = vec4(0.0);
	for (int i = 0; i < 2; i++) {
		sum += s[i].y * float(i + 1);
		s[i].x.w = float(i) + 5.0;
	}
	o1 = sum;
	o2 = s[0].x + s[1].x;

	S r = S(a, b);
	for (int i = 0; i < count; i++) {
		r.y += r.x;
		r.x.x = r.y.w;
	}
	o3 = r.y;
}
