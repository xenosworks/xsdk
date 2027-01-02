#version 450
// roundEven of a vec4 and a float, and round.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
layout(location = 2) out vec4 o2;

void main()
{
	o0 = roundEven(u);
	o1 = vec4(roundEven(u.x));
	o2 = round(u);
}
