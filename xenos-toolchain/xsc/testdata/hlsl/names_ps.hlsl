// Inputs each read, which need no names, for tests/test_stripped_names.py.
struct Inputs
{
	float4 c : COLOR0;
	float3x3 m : TEXCOORD0;
	float4 t : TEXCOORD4;
};

float4 main(Inputs i) : COLOR0
{
	return i.c + i.t + float4(mul(float3(1, 2, 3), i.m), 1);
}
