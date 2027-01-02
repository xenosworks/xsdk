// A bool interpolant, in its register's x alone, read in every lane.
float4 main(nointerpolation bool lit : TEXCOORD0) : COLOR0
{
    return lit ? 1.0 : 0.25;
}
