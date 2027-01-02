// HLSL's int and bool vectors, set as floats as D3D9 sets them, for tests/test_block_ints.py.
struct T
{
	float4 x;
	int3 n;
};

int3 n;
bool4 lit;
int4 rows[2];
T t;

cbuffer Block
{
	int3 limits;
	int one;
};

struct Out
{
	float4 c0 : COLOR0;
	float4 c1 : COLOR1;
	float4 c2 : COLOR2;
};

Out main(float4 a : TEXCOORD0)
{
	Out o;
	o.c0 = float4(n > int3(3, 10, -8), one);
	o.c1 = float4(lit) + float4(rows[1]);
	o.c2 = float4(t.n == limits, any(lit.yz));
	return o;
}
