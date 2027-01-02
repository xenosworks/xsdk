#version 450
// Two stores into parts of one colour, one over another, and a colour beside them stored whole alone.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 two;
layout(location = 1) out vec4 over;
layout(location = 2) out vec4 whole;

void main()
{
    two = u;
    two.x = 5.0;
    two.w = v.y;
    over = u;
    over.x = 5.0;
    over.x = 6.0;
    whole = v;
}
