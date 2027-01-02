#version 450
// Arrays between stages, a location an element: each element read at a constant index.
layout(location = 0) in vec4 colors[2];
layout(location = 2) in vec2 pairs[3];
layout(location = 5) in float floats[4];
layout(location = 9) flat in ivec2 ints[2];
layout(location = 0) out vec4 second;
layout(location = 1) out vec4 sum;
layout(location = 2) out vec4 swizzled;
layout(location = 3) out vec4 scalars;

void main()
{
    second = colors[1];
    sum = colors[0] + colors[1] * 2.0;
    swizzled = vec4(pairs[2].yx, pairs[0].x, colors[1].z);
    scalars = vec4(floats[3], floats[0], ints[1].y, ints[0].x);
}
