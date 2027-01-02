#version 450
// Selects between values a sum of the two would round away or make NaN.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3;

void main()
{
	o0 = vec4(u.x > 0.0 ? 1.0 : 1e9, u.x > 0.0 ? 1e9 : 1.0, u.x > 0.0 ? u.y : 1e30, u.x > 0.0 ? 1.0 : 0.0);
	vec4 over = 1.0 / u;
	o1 = mix(over, vec4(0.0), equal(u, vec4(0.0)));
	float d = u.y / u.x;
	o2 = vec4(u.x == 0.0 ? 0.25 : d, u.x != 0.0 ? d : 0.5, mix(u.zw, vec2(1e9, 3.0), greaterThan(u.xy, vec2(0.0))));
	o3 = mix(vec4(0.1, 1e9, u.zw), vec4(1e9, 0.1, u.xy), lessThan(u, vec4(0.0)));
}
