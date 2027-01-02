#version 450
// loop_uniform.frag with a store into part of the colour after the loop: refused, where the store was dropped.
layout(location = 0) uniform int u_count;
layout(location = 0) out vec4 o_color;

void main()
{
    vec4 sum = vec4(0.0);
    for (int i = 0; i < u_count; i++)
        sum += vec4(0.12);
    o_color = sum;
    o_color.a = 1.0;
}
