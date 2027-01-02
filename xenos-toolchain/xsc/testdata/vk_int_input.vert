#version 450
// A scalar int attribute, which its fetch leaves as (k, 0, 0, 1), compared, scaled and as an index.
layout(location = 0) in vec4 a_position;
layout(location = 1) in int k;
layout(push_constant) uniform Push { vec4 rows[5]; } pc;
layout(location = 0) out vec4 v_compared;
layout(location = 1) out vec4 v_scaled;

void main()
{
    gl_Position = a_position;
    v_compared = vec4(k > 3 ? 1.0 : 0.25);
    v_scaled = pc.rows[k] + vec4(float(k) * 0.5);
}
