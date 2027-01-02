#version 450
// A store into part of a varying beside gl_PointSize.
layout(location = 0) in vec4 a_position;
layout(location = 0) out vec4 v_color;

void main()
{
    gl_Position = a_position;
    gl_PointSize = 3.0;
    v_color = a_position;
    v_color.x = 5.0;
}
