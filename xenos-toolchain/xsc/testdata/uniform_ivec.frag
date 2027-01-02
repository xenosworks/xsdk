#version 450
// A bare int vector, SPIR-V by glslang -G --target-env opengl,
// whose bits the shader core reads as a float's:
// refused, where it compiled and compared with next to nothing.
layout(location = 0) out vec4 o_color;
layout(location = 4) uniform ivec3 v;

void main()
{
	o_color = vec4(equal(v, ivec3(3, 0, 1)), 1.0);
}
