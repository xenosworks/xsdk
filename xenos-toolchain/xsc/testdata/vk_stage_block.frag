#version 450
// Blocks and a struct between stages: members at locations in turn and at their own.
struct Light {
    vec4 color;
    vec2 at[2];
};
layout(location = 0) in Surface
{
    vec4 color;
    vec2 pairs[2];
    layout(location = 5) mat2 turn;
    flat ivec3 ids;
} surface;
layout(location = 8) in Light light;
layout(location = 0) out vec4 first;
layout(location = 1) out vec4 pairs;
layout(location = 2) out vec4 turned;
layout(location = 3) out vec4 lit;

void main()
{
    first = surface.color;
    pairs = vec4(surface.pairs[1], float(surface.ids.z), float(surface.ids.x));
    turned = vec4(surface.turn * vec2(1.0, 2.0), surface.turn[1]);
    lit = light.color * light.at[1].y;
}
