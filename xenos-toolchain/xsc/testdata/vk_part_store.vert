#version 450
// Stores into part of a varying, one reading it back, and of gl_Position, which took 5 for all four lanes.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_swizzle;
layout(location = 1) out vec4 v_lane;

void main()
{
    gl_Position = a_position;
    gl_Position.x = 5.0;
    v_swizzle = a_color;
    v_swizzle.yz = a_position.xy;
    v_lane = a_color;
    v_lane.x = v_lane.y;
}
