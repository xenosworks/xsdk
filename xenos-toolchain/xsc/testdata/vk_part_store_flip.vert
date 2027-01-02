#version 450
// OpenGL's clip space made Vulkan's, from gl_Position itself. It was refused.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 0) out vec4 v_color;

void main()
{
    gl_Position = a_position;
    gl_Position.y = -gl_Position.y;
    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;
    v_color = a_color;
}
