#version 450
// The other end of vk_stage_outputs.vert, its declarations the same.
struct Light {
    vec4 color;
    vec2 at[2];
};
layout(location = 0) in vec4 v_colors[2];
layout(location = 2) in mat2 v_turn;
layout(location = 4) in Surface
{
    vec4 color;
    flat ivec3 ids;
    layout(location = 7) vec2 pairs[2];
} v_surface;
layout(location = 9) in Light v_light;
layout(location = 0) out vec4 colors;
layout(location = 1) out vec4 turned;
layout(location = 2) out vec4 surface;
layout(location = 3) out vec4 light;

void main()
{
    colors = v_colors[0] + v_colors[1] * 100.0;
    turned = vec4(v_turn[0], v_turn[1]);
    surface = vec4(v_surface.color.y, v_surface.ids.y, v_surface.pairs[1]);
    light = vec4(v_light.at[0], v_light.at[1]) + v_light.color;
}
