#version 450
// A scalar uint attribute, compared and selected on.
layout(location = 0) in vec4 a_position;
layout(location = 1) in uint k;
layout(location = 0) out vec4 v_picked;

void main()
{
    gl_Position = a_position;
    v_picked = k == 4u ? a_position : vec4(9.0);
}
