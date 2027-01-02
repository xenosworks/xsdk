#version 450
// Arithmetic on a flat int, each result splatted.
layout(location = 0) flat in int k;
layout(location = 1) in vec4 u;
layout(location = 0) out vec4 scaled;
layout(location = 1) out vec4 divided;
layout(location = 2) out vec4 bits;
layout(location = 3) out vec4 weight;

void main()
{
    scaled = vec4(float(k) * 0.5);
    divided = vec4(float(k / 3) + float(k % 3) * 0.25);
    bits = vec4(float(k << 1) + float(k & 1) * 0.5);
    weight = mix(vec4(0.0), u, float(k) * 0.25);
}
