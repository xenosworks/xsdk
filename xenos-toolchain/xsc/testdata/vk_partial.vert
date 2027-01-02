#version 450
// gl_Position and varyings stored in parts alone, one part under an if.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec4 v_part;

void main()
{
    gl_Position.xyz = a_position.xyz * 2.0;
    gl_Position.w = 1.0;
    v_color.rgb = a_color.rgb;
    v_color.a = a_position.x;
    v_part.xy = a_color.zw;
    if (a_position.x > 0.0)
        v_part.x = 9.0;
}
