#version 450
// A store into part of the colour before the whole of it, which changes nothing: right before too.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o_color;

void main()
{
    o_color.x = 5.0;
    o_color = u;
}
