#version 450
// A point size stored before an if/else, which the unroller takes.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;

void main()
{
    gl_Position = a_position;
    gl_PointSize = a_color.y;
    if (a_position.x > 0.0)
        v_color = a_color;
    else
        v_color = a_position;
}
