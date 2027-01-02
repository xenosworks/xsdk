#version 450
// A second colour a loop works out, which the loops' lowering takes.
layout(location = 0) in vec4 v_color;
layout(location = 0, index = 1) out vec4 o_second;
layout(push_constant) uniform Push {
	vec4 a;
	vec4 b;
} push;

void main()
{
	vec4 sum = vec4(0.0);
	for (int i = 0; i < int(push.a.x); i++)
		sum += v_color * push.b;
	o_second = sum;
}
