#version 450
// Writes a built-in xost doesn't know: refused, where the store was dropped.
#extension GL_ARB_shader_viewport_layer_array : require
layout(location = 0) in vec4 a_position;

void main()
{
	gl_Position = a_position;
	gl_Layer = 2;
}
