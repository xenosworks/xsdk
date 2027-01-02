#version 450
// A colour that is a matrix's product and nothing more, which exported nothing.
layout(location = 0) in vec4 u;
layout(push_constant) uniform Push { mat4 m; } pc;
layout(location = 0) out vec4 o_color;

void main()
{
    o_color = pc.m * u;
}
