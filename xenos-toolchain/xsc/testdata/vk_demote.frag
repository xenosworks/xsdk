#version 450
// discard in a function, a loop and an arm, SPIR-V by glslang -V --target-env vulkan1.3, which makes each an
// OpDemoteToHelperInvocation: none killed a pixel.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o_color;

vec4 kept(vec4 c)
{
	if (c.x < 0.0)
		discard;
	return c * 2.0;
}

void main()
{
	o_color = kept(a);
	for (int i = 0; i < 2; i++) {
		if (b[i] < float(i))
			discard;
		o_color += b;
	}
	if (b.z > 5.0) {
		discard;
		o_color = a;
	} else {
		o_color.w = 1.0;
	}
}
