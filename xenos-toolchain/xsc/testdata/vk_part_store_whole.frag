#version 450
// A colour read back whole, stored again, and then its alpha alone. It was refused, for the second whole store.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o_color;

void main()
{
    o_color = u;
    o_color *= 2.0;
    o_color.a = 1.0;
}
