#version 450
// Arrays, a matrix, a block and a struct for the next stage: whole, by element and in part.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
struct Light {
    vec4 color;
    vec2 at[2];
};
layout(location = 0) out vec4 v_colors[2];
layout(location = 2) out mat2 v_turn;
layout(location = 4) out Surface
{
    vec4 color;
    flat ivec3 ids;
    layout(location = 7) vec2 pairs[2];
} v_surface;
layout(location = 9) out Light v_light;

void main()
{
    gl_Position = a_position;
    v_colors = vec4[2](a_color, a_position);
    v_turn[0] = a_position.xy;
    v_turn[1] = vec2(1.0, a_color.x);
    v_surface.color = a_color;
    v_surface.color.w = 1.0;
    if (a_position.x > 0.0)
        v_surface.color.y = 6.0;
    v_surface.ids = ivec3(5, -6, 7);
    for (int i = 0; i < 2; i++)
        v_surface.pairs[i] = a_color.xy * float(i + 2);
    v_light = Light(a_position, vec2[2](a_color.zw, vec2(2.0, 3.0)));
}
