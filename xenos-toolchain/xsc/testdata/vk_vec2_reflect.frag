#version 450
// reflect and refract of vec2s and floats about computed normals; w's refraction is past the critical angle, so zero.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;

void main()
{
	vec2 n = v.xy * 0.5;
	o0 = vec4(reflect(u.xy, n), reflect(u.x, n.y), reflect(u.y, u.y));
	o1 = vec4(refract(u.xy, n, 0.75), refract(u.x, n.y, 0.75), refract(u.xy, n.yx, 4.0).x);
}
