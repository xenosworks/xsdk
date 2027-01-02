#version 450
// A point size stored each pass of an unrolled loop, beside a local stored twice.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;

void main()
{
    gl_Position = a_position;
    vec4 sum = a_color;
    for (int i = 0; i < 3; i++) {
        sum += a_color;
        gl_PointSize = sum.y;
    }
    v_color = sum;
}
