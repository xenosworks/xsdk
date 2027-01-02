// Attributes each read, which need no names, for tests/test_stripped_names.py.
struct Inputs
{
	float4 p : POSITION;
	float4 n : NORMAL;
	float4 t : TEXCOORD0;
};

struct Outputs
{
	float4 p : POSITION;
	float4 t : TEXCOORD0;
};

Outputs main(Inputs i)
{
	Outputs o;
	o.p = i.p;
	o.t = i.n + i.t;
	return o;
}
