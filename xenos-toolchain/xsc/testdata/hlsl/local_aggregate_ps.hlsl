// Local structs, arrays and a matrix, out of uniforms whole and of a function, for tests/test_local_aggregates.py.
struct S
{
	float4 x;
	float4 y;
};

S whole;
float4 rows[3];
float4x4 m;

S swapped(S s)
{
	S r;
	r.x = s.y;
	r.y = s.x;
	return r;
}

struct Out
{
	float4 c0 : COLOR0;
	float4 c1 : COLOR1;
	float4 c2 : COLOR2;
	float4 c3 : COLOR3;
};

Out main(float4 a : TEXCOORD0, float4 b : TEXCOORD1)
{
	Out o;
	S s = whole;
	if (a.x > 0)
		s = swapped(s);
	o.c0 = s.x + s.y * 10;

	float4 t[3] = rows;
	t[1] = a;
	t[2].yz = b.xw;
	float4 sum = 0;
	for (int i = 0; i < 3; i++)
		sum += t[i] * (i + 1);
	o.c1 = sum;

	float4x4 n = m;
	n[1] = b;
	n[2][3] = 7;
	o.c2 = mul(a, n);
	o.c3 = mul(n, a) + n[1];
	return o;
}
