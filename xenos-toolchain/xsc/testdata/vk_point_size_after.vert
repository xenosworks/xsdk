#version 450
// A point size one arm changes, and one stored after an early return.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;

void main()
{
    gl_Position = a_position;
    v_color = a_color;
    gl_PointSize = 2.0;
    if (a_position.x > 0.0)
        gl_PointSize = a_color.z;
    if (a_position.y > 0.0)
        return;
    gl_PointSize = gl_PointSize + a_color.w;
}
