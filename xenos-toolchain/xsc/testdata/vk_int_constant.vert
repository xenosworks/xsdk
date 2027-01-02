#version 450
// Int constants in flat varyings and an attribute compared with one.
layout(location = 0) in vec4 a_position;
layout(location = 1) in uvec4 a_index;
layout(location = 0) flat out ivec2 v_pair;
layout(location = 1) flat out uvec3 v_three;
layout(location = 2) flat out uvec3 v_index;
layout(location = 3) out vec4 v_same;

void main()
{
    gl_Position = a_position;
    v_pair = ivec2(3, -4);
    v_three = uvec3(1u, 70000u, 0u);
    v_index = a_index.xyz;
    v_same = vec4(equal(a_index, uvec4(3u, 1u, 4u, 1u)));
}
