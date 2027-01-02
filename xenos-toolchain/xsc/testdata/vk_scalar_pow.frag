#version 450
// A pow of floats, its one value read in every lane: splatted, times a vector, as a mix's weight, in one channel,
// squared and in a condition.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;

void main()
{
	float p = pow(u.x, u.y);
	o0 = vec4(p);
	o1 = u * pow(u.x, 2.2);
	o2 = mix(u, u.wzyx, pow(1.0 - u.x, 5.0));
	o3 = vec4(1.0 - p, pow(p, 2.0), p > 0.5 ? 1.0 : 0.0, clamp(p, 0.25, 0.75));
}
