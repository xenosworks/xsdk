#version 450
// A colour read before it's stored, and not to store the rest of it back: refused.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o_color;

void main()
{
    o_color.x = u.x;
    vec4 t = o_color;
    vec4 r;
    o_color = t + r;
}
