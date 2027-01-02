#version 450
// Colours stored in parts alone: parts that make a whole, one that doesn't, and swizzles.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 whole;
layout(location = 1) out vec4 one;
layout(location = 2) out vec4 swizzled;
layout(location = 3) out vec4 each;

void main()
{
    whole.rgb = u.rgb;
    whole.a = 1.0;
    one.y = v.x;
    swizzled.wx = v.xy;
    swizzled.zy = u.xy * 2.0;
    each.x = 0.0;
    each.z = u.y;
    each.y = v.y + 1.0;
}
