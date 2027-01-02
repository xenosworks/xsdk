// An array's element past its first, read without the first, for tests/test_stripped_names.py.
struct A
{
	float4 x : TEXCOORD0;
	float4 y : TEXCOORD1;
};

struct Inputs
{
	A a[2];
	float4 c : COLOR0;
};

float4 main(Inputs i) : COLOR0
{
	return i.c + i.a[1].y;
}
