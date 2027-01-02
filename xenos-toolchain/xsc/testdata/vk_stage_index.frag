#version 450
// An array between stages at an index known only when the shader runs: refused.
layout(location = 0) in vec4 colors[4];
layout(location = 4) flat in int at;
layout(location = 0) out vec4 o_color;

void main()
{
    o_color = colors[at];
}
