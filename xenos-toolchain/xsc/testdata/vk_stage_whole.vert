#version 450
// An array and a matrix for the next stage stored whole, and a block of one vector.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_colors[2];
layout(location = 2) out mat4 v_turn;
layout(location = 6) out Surface { vec4 color; } v_surface;

void main()
{
    gl_Position = a_position;
    v_colors = vec4[2](a_color, a_position);
    v_turn = mat4(a_color, a_position, a_color.wzyx, vec4(1.0));
    v_surface.color = a_position;
}
