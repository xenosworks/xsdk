// An attribute array's element past its first, read without the first, for tests/test_stripped_names.py.
struct Inputs
{
	float4 p : POSITION;
	float4 n : NORMAL;
	float4 b[2] : TEXCOORD0;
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
	o.t = i.n + i.b[1];
	return o;
}
