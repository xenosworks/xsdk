#version 450
// An int vector compared with constants: each by its number, not its bits.
layout(location = 0) flat in ivec3 k;
layout(location = 1) flat in uvec2 n;
layout(location = 0) out vec4 greater;
layout(location = 1) out vec4 same;
layout(location = 2) out vec4 mixed;
layout(location = 3) out vec4 passes;

void main()
{
    greater = vec4(vec3(greaterThan(k, ivec3(3))), 1.0);
    same = vec4(k == ivec3(5, -2, 9), notEqual(k, ivec3(5, 3, 9)));
    mixed = vec4(mix(vec2(1.0), vec2(2.0), greaterThan(n, uvec2(3u, 70000u))), equal(n, uvec2(3u, 70001u)));
    ivec2 last;
    for (int i = 0; i < 3; i++)
        last = ivec2(i);
    passes = vec4(lessThanEqual(k.xy, last), lessThan(ivec2(1, -1), k.xy));
}
