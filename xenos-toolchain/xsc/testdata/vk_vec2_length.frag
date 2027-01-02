#version 450
// length, distance and normalize of vec2s whose registers hold more past y, and of floats.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;
layout(push_constant) uniform Push { vec4 k; };

void main()
{
	vec2 c = u.xy + v.xy;
	o0 = vec4(length(u.xy), distance(u.xy, v.xy), length(u.x), distance(u.x, v.x));
	o1 = vec4(normalize(u.xy), normalize(c));
	o2 = vec4(length(c), length(u.xy - v.xy), normalize(u.x), normalize(v.y));
	o3 = vec4(length(u.zw), length(u.xyz), length(u), length(k.xy));
}
