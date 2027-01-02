#version 450
// Arrays between stages read at an unrolled loop's counter, whole and by component, and in an arm.
layout(location = 0) in vec4 colors[3];
layout(location = 3) in vec2 pairs[2][2];
layout(location = 0) out vec4 weighted;
layout(location = 1) out vec4 diagonal;
layout(location = 2) out vec4 nested;
layout(location = 3) out vec4 chosen;

void main()
{
    weighted = vec4(0.0);
    diagonal = vec4(1.0);
    nested = vec4(0.0);
    for (int i = 0; i < 3; i++) {
        weighted += colors[i] * float(i + 1);
        diagonal[i] = colors[i][i];
    }
    for (int i = 0; i < 2; i++)
        nested += vec4(pairs[i][0], pairs[1 - i][1]) * float(i + 1);
    if (colors[0].x > 0.0)
        chosen = colors[2];
    else
        chosen = colors[1];
}
