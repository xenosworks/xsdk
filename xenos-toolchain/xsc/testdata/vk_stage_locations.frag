#version 450
// An array that runs past the last interpolator: refused.
layout(location = 14) in vec4 colors[3];
layout(location = 0) out vec4 o_color;

void main()
{
    o_color = colors[2];
}
