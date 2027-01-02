// Products of a changed matrix, held by columns, and a uniform one, held by rows, for tests/test_local_aggregates.py.
float4x4 m;
float4x4 k;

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
	float4x4 n = m;
	n[1] = b;
	o.c0 = mul(a, mul(n, k));
	o.c1 = mul(mul(k, n), a);
	o.c2 = mul(n, k)[2];
	o.c3 = mul(a, mul(m, k));
	return o;
}
