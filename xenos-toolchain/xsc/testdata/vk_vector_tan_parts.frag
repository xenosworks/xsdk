#version 450
// tan of a vec2 and a vec3, each lane its own, beside floats' tans.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;

void main()
{
	o0 = vec4(tan(u.xy), tan(u.w), tan(u.z));
	o1 = vec4(tan(u.wzy), 1.0);
}
