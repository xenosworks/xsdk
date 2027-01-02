#version 450
// Integer quotients and remainders of computed and constant divisors, of both signs.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;

void main()
{
	int a = int(u.x), b = int(u.y);
	o0 = vec4(a / b, a % b, a / 7, a % 7);
	o1 = vec4(a / -3, a % -3, a / 1000, a % 1024);
}
