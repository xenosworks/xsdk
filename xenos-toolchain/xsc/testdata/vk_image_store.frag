#version 450
// A store to an image, which vanished: refused.
layout(location = 0) in vec4 a;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0, rgba8) uniform writeonly image2D image;

void main()
{
	o_color = a;
	imageStore(image, ivec2(1, 2), a);
}
