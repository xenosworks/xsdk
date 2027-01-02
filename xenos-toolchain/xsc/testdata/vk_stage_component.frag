#version 450
// An input at its location's third component, which xost read from its first: refused.
layout(location = 0, component = 2) in vec2 pair;
layout(location = 0) out vec4 o_color;

void main()
{
    o_color = pair.xyxy;
}
