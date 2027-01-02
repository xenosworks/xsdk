// An array's element past its first, read without the first, for tests/test_stripped_names.py.
struct Inputs
{
	float3x3 m[2] : TEXCOORD0;
	float4 t : TEXCOORD7;
};

float4 main(Inputs i) : COLOR0
{
	return i.t + float4(mul(float3(1, 2, 3), i.m[1]), 1);
}
