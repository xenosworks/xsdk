#version 450
// Locals stored in parts alone, in a line, by a loop and by an if with no else.
layout(location = 0) in vec4 u;
layout(location = 1) in vec4 v;
layout(location = 0) out vec4 line;
layout(location = 1) out vec4 looped;
layout(location = 2) out vec4 chosen;

void main()
{
    vec4 t;
    t.rgb = u.rgb * 2.0;
    t.a = v.x;
    line = t + 1.0;
    vec4 s;
    for (int i = 0; i < 4; i++)
        s[i] = u[i] * float(i);
    looped = s;
    vec3 r;
    r.x = v.x;
    r.zy = v.yz;
    if (u.x > 1.0)
        r.y = 5.0;
    chosen = vec4(r, 1.0);
}
