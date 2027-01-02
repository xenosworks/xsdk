// HLSL's flat inputs: nointerpolation, and an int, which glslang makes flat by itself. Packed by semantic, TEXCOORD0
// is interpolator 0, then TEXCOORD1 to 5, then COLOR0.
struct PS_IN
{
	float4 color : COLOR0;
	nointerpolation float4 held : TEXCOORD1;
	float2 uv : TEXCOORD0;
	int index : TEXCOORD2;
	nointerpolation float2x2 m : TEXCOORD4;
	float4 last : TEXCOORD3;
};

float4 main(PS_IN i) : COLOR0
{
	return i.color * i.held + i.uv.xyxy * i.index + i.last * mul(i.uv, i.m).xyxy;
}
