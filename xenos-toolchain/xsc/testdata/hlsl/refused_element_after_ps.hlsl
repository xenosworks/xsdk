// An array's element past its first, read without the first, for tests/test_stripped_names.py.
struct Inputs
{
	float4 c : COLOR0;
	float4 t[2] : TEXCOORD0;
};

float4 main(Inputs i) : COLOR0
{
	return i.c + i.t[1];
}
