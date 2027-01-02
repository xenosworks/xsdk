#version 450
// A clip distance that's no plane's, beside an if/else: refused.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;
out gl_PerVertex
{
    vec4 gl_Position;
    float gl_PointSize;
    float gl_ClipDistance[3];
};

void main()
{
    gl_Position = a_position;
    gl_ClipDistance[0] = 1.0;
    if (a_position.x > 0.0)
        v_color = a_color;
    else
        v_color = a_position;
}
