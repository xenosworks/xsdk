#version 450
// A flat int and a flat uint, in their registers' x alone, compared and selected on.
layout(location = 0) flat in int k;
layout(location = 1) flat in uint q;
layout(location = 2) in vec4 u;
layout(location = 0) out vec4 one;
layout(location = 1) out vec4 pick;
layout(location = 2) out vec4 equal;
layout(location = 3) out vec4 both;

void main()
{
    one = vec4(k > 3 ? 1.0 : 0.0);
    pick = k > 3 ? u : vec4(9.0);
    equal = vec4(q == 3u ? 1.0 : 0.0);
    both = vec4(k > 3 && q < 9u ? 2.0 : 5.0);
}
