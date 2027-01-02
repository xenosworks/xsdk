#version 450
// Clip distances stored before an if/else, in both its arms and after it.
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
    gl_Position = a_position;
    gl_ClipDistance[0] = dot(gl_Position, pc.planes[1]);
    if (a_position.x > 0.0) {
        v_color = a_color;
        gl_ClipDistance[1] = dot(gl_Position, pc.planes[0]);
    } else {
        v_color = a_position;
        gl_ClipDistance[1] = dot(gl_Position, pc.planes[0]);
    }
    gl_ClipDistance[2] = dot(pc.planes[2], gl_Position);
}
