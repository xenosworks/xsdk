#version 450
// Flat inputs of each kind beside blended ones, whose locations are 1, 4, 6, 9, 10 and 13; the rest are flat.
struct Pair { vec4 a; vec2 b; };
layout(location = 0) flat in float k;
layout(location = 1) in vec4 smooth_color;
layout(location = 2) flat in int table[2];
layout(location = 4) in Block {
	vec4 blended;
	flat vec4 held;
	vec2 also_blended;
} block;
layout(location = 7) flat in mat2 m;
layout(location = 9) in mat2x2 blended_matrix_low;
layout(location = 11) flat in Pair pair;
layout(location = 13) in vec2 last;
layout(location = 0) out vec4 o_color;

void main()
{
	o_color = smooth_color * k + block.blended * float(table[0] + table[1]) + block.held
		+ vec4(m * block.also_blended, blended_matrix_low * last) + pair.a * pair.b.x + pair.b.xyxy;
}
