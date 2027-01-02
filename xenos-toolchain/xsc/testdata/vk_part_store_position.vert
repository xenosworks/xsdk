#version 450
// gl_Position stored in parts alone, whose last store, 1, was once taken for the whole.
layout(location = 0) in vec4 a_position;
layout(location = 0) out vec4 v_color;

void main()
{
    gl_Position.xyz = a_position.xyz;
    gl_Position.w = 1.0;
    v_color = a_position;
}
