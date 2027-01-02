#version 450
// A clip distance a pass of an unrolled loop, the position changed in part before it.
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
    gl_Position = a_position;
    gl_Position.y = -gl_Position.y;
    for (int i = 0; i < 3; i++)
        gl_ClipDistance[i] = dot(gl_Position, pc.planes[i]);
}
