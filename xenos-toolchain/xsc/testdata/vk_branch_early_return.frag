#version 450
// The colour set by an arm that returns, and after it.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	if (u.x > 0.0) {
		o = vec4(1.0);
		return;
	}
	o = u;
}
