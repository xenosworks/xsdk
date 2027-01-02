#version 450
// A store into part of a colour already stored whole, with no loop, if or discard: a component, a swizzle out of order,
// several components, and o.a = 1.0 last. Each gave u.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 one;
layout(location = 1) out vec4 swizzle;
layout(location = 2) out vec4 several;
layout(location = 3) out vec4 alpha;

void main()
{
    one = u;
    one.x = 5.0;
    swizzle = u;
    swizzle.zy = v.xy;
    several = u;
    several.rgb = v.rgb;
    alpha = u;
    alpha.a = 1.0;
}
