#version 450
// Soft stripes of every colour, moving sideways; the same all the way down.
layout(location = 0) in vec4 v_place;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push {
	vec4 seconds;
} push;

void main()
{
	o_color = vec4(0.6 + 0.4 * cos(v_place.xxx * 9.0 - push.seconds.xxx * 1.5 + vec3(0.0, 2.1, 4.2)), 0.7);
}
