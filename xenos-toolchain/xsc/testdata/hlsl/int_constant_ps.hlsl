// An int vector compared with a constant.
float4 main(nointerpolation int3 k : TEXCOORD0) : COLOR0
{
    return float4(k > int3(4, -5, 4) ? float3(1.0, 2.0, 3.0) : float3(0.0, 0.25, 0.5), 1.0);
}
