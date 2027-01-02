#version 450
// A push constant's struct copied whole, its ints read by no one, and loops an int, a component and an element count.
struct T
{
	vec4 x;
	ivec3 n;
	uint u;
};

layout(location = 0) in vec4 a;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push
{
	T t;
	int count;
	ivec4 counts;
	ivec4 more[2];
} pc;

void main()
{
	T t = pc.t;
	vec4 sum = t.x;
	for (int i = 0; i < pc.count; i++)
		sum += a;
	for (int i = 0; i < pc.counts.y; i++)
		sum += a * 0.5;
	for (int i = 0; i < pc.more[1].z; i++)
		sum += a * 0.25;
	o_color = sum;
}
