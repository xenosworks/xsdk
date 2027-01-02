// Local structs and arrays in a vertex shader, for tests/test_local_aggregates.py.
struct S
{
	float4 x;
	float4 y;
};

S pair(float4 x, float4 y)
{
	S s = { y, x };
	return s;
}

struct Out
{
	float4 position : POSITION;
	float4 c : COLOR0;
	float4 t : TEXCOORD0;
};

Out main(float4 p : POSITION, float4 q : COLOR0)
{
	Out o;
	S s[2] = { pair(p, q), pair(q, p) };
	if (q.x > 0)
		s[1].x.y = 4;
	o.position = s[1].x;
	o.c = s[0].x + s[0].y * 10;
	o.t = s[1].y;
	return o;
}
