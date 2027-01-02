#version 450
// An array between stages copied whole into a local.
layout(location = 0) in vec4 colors[2];
layout(location = 0) out vec4 o_color;

void main()
{
    vec4 copy[2] = colors;
    o_color = copy[1];
}
