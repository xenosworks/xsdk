#version 450
// A discard and then an if in one arm, by glslang -V --target-env vulkan1.3: refused.
layout(location = 0) in vec4 a;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = a;
	if (a.x < 0.0) {
		discard;
		if (a.y > 0.0)
			o_color = a * 2.0;
	}
}
