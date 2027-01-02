// An array at one semantic, whose elements glslang gives no semantics of their own: refused.
float4 main(float4 colors[2] : TEXCOORD0) : COLOR0
{
    return colors[1];
}
