#version 450
// A local matrix's column at an index only the pixel knows.
layout(location = 0) in vec4 a;
layout(location = 1) in vec4 b;
layout(location = 0) out vec4 o0;

void main()
{
	mat2 m = mat2(a.xy, b.xy);
	o0 = m[int(a.x)].xyxy;
}
