#version 450
// Two colours, the second alone stored into in part.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 first;
layout(location = 1) out vec4 second;

void main()
{
    first = u;
    second = v;
    second.x = 5.0;
}
