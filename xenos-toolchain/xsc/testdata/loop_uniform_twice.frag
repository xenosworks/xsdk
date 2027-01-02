#version 450
// loop_uniform.frag with two stores in its body: refused, where the second was dropped.
layout(location = 0) uniform int u_count;
layout(location = 0) out vec4 o_color;

void main()
{
    vec4 sum = vec4(0.0);
    for (int i = 0; i < u_count; i++) {
        sum += vec4(0.12);
        sum.x += 1.0;
    }
    o_color = sum;
}
