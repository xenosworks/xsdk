#version 450
// A position and its distance to one plane in each arm, and a point size beside them.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;
layout(push_constant) uniform Push { vec4 planes[3]; } pc;
out gl_PerVertex
{
    vec4 gl_Position;
    float gl_PointSize;
    float gl_ClipDistance[3];
};

void main()
{
    v_color = a_color;
    if (a_position.x > 0.0) {
        gl_Position = a_position;
        gl_ClipDistance[0] = dot(gl_Position, pc.planes[2]);
        gl_PointSize = 5.0;
    } else {
        gl_Position = a_color;
        gl_ClipDistance[0] = dot(gl_Position, pc.planes[2]);
        gl_PointSize = 3.0;
    }
}
