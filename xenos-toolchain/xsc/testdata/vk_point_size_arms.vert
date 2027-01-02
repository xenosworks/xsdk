#version 450
// A point size of each arm's own, one arm then storing it again.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;

void main()
{
    gl_Position = a_position;
    if (a_position.x > 0.0) {
        v_color = a_color;
        gl_PointSize = a_color.y;
    } else {
        v_color = a_position;
        gl_PointSize = 9.0;
        gl_PointSize = a_color.z;
    }
}
