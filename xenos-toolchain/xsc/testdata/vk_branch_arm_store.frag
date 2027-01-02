#version 450
// The colour set in an if/else inside an arm, then after it in that arm.
layout(location = 0) in vec4 u;
layout(location = 0) out vec4 o;

void main()
{
	if (u.x > 0.0) {
		if (u.y > 0.5)
			o = vec4(1.0);
		else
			o = vec4(2.0);
		o = u;
	} else {
		o = vec4(3.0);
	}
}
