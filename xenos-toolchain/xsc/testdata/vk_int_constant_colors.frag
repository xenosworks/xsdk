#version 450
// Int vector constants as colours, whose bits as floats are tiny or not numbers.
layout(location = 0) out uvec4 ones;
layout(location = 1) out ivec4 mixed;
layout(location = 2) out uvec4 large;
layout(location = 3) out ivec2 pair;

void main()
{
    ones = uvec4(1u);
    mixed = ivec4(-1, 2, -3, 0);
    large = uvec4(5u, 70000u, 3000000000u, 0u);
    pair = ivec2(-2147483648, 65536);
}
