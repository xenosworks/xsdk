#version 450
// Stores into part of a colour that read it back, of itself and of another.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 lane;
layout(location = 1) out vec4 scaled;
layout(location = 2) out vec4 other;

void main()
{
    lane = u;
    lane.x = lane.y;
    scaled = u;
    scaled.rgb *= v.x;
    other = v;
    other.rgb = scaled.bgr;
}
