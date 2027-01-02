#version 450
// Vertex inputs that take more than a location: an array and a matrix.
layout(location = 0) in vec4 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec4 a_pair[2];
layout(location = 4) in mat4 a_model;
layout(location = 0) out vec4 v_color;
layout(location = 1) out vec4 v_product;
layout(location = 2) out vec4 v_column;

void main()
{
    gl_Position = a_position;
    v_color = a_color + a_pair[0] + a_pair[1] * 10.0;
    v_product = a_model * vec4(1.0, 2.0, 3.0, 4.0);
    v_column = a_model[3];
}
