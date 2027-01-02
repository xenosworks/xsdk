// An input after one nobody reads, for tests/test_stripped_names.py.
struct Inputs
{
	float4 c : COLOR0;
	float4 t : TEXCOORD0;
};

float4 main(Inputs i) : COLOR0
{
	return i.t;
}
