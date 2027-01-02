#version 450
// Reads a built-in, gl_VertexIndex, whose number a test changes.
layout(location = 0) in vec4 a_position;

void main()
{
	gl_Position = a_position * float(gl_VertexIndex);
}
