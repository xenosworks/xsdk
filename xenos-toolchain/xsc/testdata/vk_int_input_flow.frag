#version 450
// A flat int an if/else, a loop's break and an index into constants read.
layout(location = 0) flat in int k;
layout(location = 1) in vec4 u;
layout(location = 0) out vec4 arm;
layout(location = 1) out vec4 counted;
layout(location = 2) out vec4 element;
layout(location = 3) out vec4 root;

const float VALUES[5] = float[5](1.0, 2.0, 4.0, 8.0, 16.0);

void main()
{
    float h = 0.5;
    if (k > 3)
        h = u.x;
    arm = vec4(h);
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 4; i++) {
        if (i >= k)
            break;
        sum += u;
    }
    counted = sum;
    element = vec4(VALUES[k]);
    root = vec4(sqrt(float(k)));
}
