#version 450
// Matrices between stages, a location a column.
layout(location = 0) in mat4 wide;
layout(location = 4) in mat3 narrow;
layout(location = 0) out vec4 product;
layout(location = 1) out vec4 row;
layout(location = 2) out vec4 column;
layout(location = 3) out vec4 rest;

void main()
{
    product = wide * vec4(1.0, 2.0, 0.0, -1.0);
    row = vec4(1.0, 2.0, 0.0, -1.0) * wide;
    column = wide[2];
    rest = vec4(narrow * vec3(1.0, 2.0, 3.0), wide[3][1]);
}
