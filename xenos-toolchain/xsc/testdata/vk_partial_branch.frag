#version 450
// Colours whose parts an if/else stores, some in one arm alone.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 both;
layout(location = 1) out vec4 after;
layout(location = 2) out vec4 changed;

void main()
{
    changed.rgb = u.rgb;
    changed.a = 0.5;
    if (u.x > 1.0) {
        both.rgb = v.rgb;
        both.a = 0.25;
        after.xy = u.zw;
        changed.g = 7.0;
    } else {
        both.rgba = u;
        after.yx = v.xy;
    }
    after.zw = v.zw;
}
