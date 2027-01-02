#version 450
// A float an if/else assigns, a constant in its else arm, read where a constant would fold.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;

void main()
{
	float h = u.x > 0.0 ? u.z : 60.0;
	o0 = vec4(h * 2.0, min(h, 50.0), max(h, 10.0), h - 60.0);
	o1 = vec4(h == 60.0 ? 1.0 : 0.0, clamp(h, 0.0, 55.0), h / 60.0, h);
	o2 = u * h;
}
