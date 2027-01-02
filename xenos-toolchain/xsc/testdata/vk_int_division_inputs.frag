#version 450
// The quotient and remainder of two int inputs, held in x alone.
layout(location = 0) flat in int a;
layout(location = 1) flat in int b;
layout(location = 0) out vec4 o;

void main()
{
	o = vec4(float(a / b), float(a % b), float(a / 3), 1.0);
}
