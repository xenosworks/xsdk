// A turning ball of flat faces in each half. On the left each face's colour is at its first corner alone, its other two
// corners holding other faces' colours, and the pixel shader's input is flat; on the right all three corners hold it
// and the input is blended. The SDK blended both.

#include "demo.h"

#include <math.h>
#include <string.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

#include DEMO_SHADERS

enum {
	TRIANGLE_CORNERS = 3,
	RINGS = 6,
	SEGMENTS = 10,
	// Two triangles a patch, but one at the poles.
	FACES = SEGMENTS * (2 * RINGS - 2),
	HALF_CORNERS = FACES * TRIANGLE_CORNERS,
	HALF_BYTES = HALF_CORNERS * CORNER_BYTES,
	EXTRA_CORNERS = 2 * QUAD_CORNERS,
	EXTRA_BYTES = EXTRA_CORNERS * CORNER_BYTES,
	PAINTS = 4,
};

static const float pi = 3.14159265f;
// A half is 8 across to 9 up.
static const float radius_x = 0.42f;
static const float radius_y = 0.42f * 16.0f / 9.0f;
static const float paints[PAINTS][3] = {
	{ 1.0f, 0.3f, 0.2f },
	{ 1.0f, 0.85f, 0.25f },
	{ 0.25f, 0.75f, 1.0f },
	{ 0.95f, 0.95f, 1.0f },
};

static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
};

static XsdkShader place;
static XsdkShader facet;
static XsdkShader flat;
static float ball[FACES][TRIANGLE_CORNERS][3];
static uint32_t ball_paints[FACES];
static volatile uint32_t *halves;
static volatile uint32_t *extras;
static uint32_t faces_shown;

// A point of the ball, rings from the top and segments around.
static void ball_point(float *point, uint32_t ring, uint32_t segment)
{
	const float down = pi * (float)ring / RINGS;
	const float around = 2.0f * pi * (float)segment / SEGMENTS;
	point[0] = sinf(down) * cosf(around);
	point[1] = cosf(down);
	point[2] = sinf(down) * sinf(around);
}

static void make_ball(void)
{
	// A patch's corners, ring and segment from its own, a triangle at a time.
	static const uint32_t patch[2][TRIANGLE_CORNERS][2] = { { { 0, 0 }, { 1, 0 }, { 1, 1 } },
		{ { 0, 0 }, { 1, 1 }, { 0, 1 } } };
	uint32_t face = 0;
	for (uint32_t ring = 0; ring < RINGS; ring++) {
		for (uint32_t segment = 0; segment < SEGMENTS; segment++) {
			for (uint32_t half = 0; half < 2; half++) {
				// The one with no width at its pole.
				if ((ring == 0 && half == 1) || (ring == RINGS - 1 && half == 0))
					continue;
				for (uint32_t c = 0; c < TRIANGLE_CORNERS; c++)
					ball_point(ball[face][c], ring + patch[half][c][0], segment + patch[half][c][1]);
				ball_paints[face++] = (ring + segment + half) % PAINTS;
			}
		}
	}
}

static NTSTATUS load(XsdkShader *shader, const XsdkBuiltShader *built)
{
	return xsdk_shader_load(shader, built->container, built->container_bytes);
}

bool demo_make(void)
{
	make_ball();
	NTSTATUS status = load(&place, &place_vert);
	if (NT_SUCCESS(status))
		status = load(&facet, &facet_frag);
	if (NT_SUCCESS(status))
		status = load(&flat, &flat_frag);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(&place, layout, 2, (const uint32_t[]){ CORNER_BYTES });
	halves = xsdk_gpu_alloc(2 * HALF_BYTES);
	extras = xsdk_gpu_alloc(EXTRA_BYTES);
	if (!NT_SUCCESS(status) || !halves || !extras) {
		xsdk_log_write("%s: making the shaders and vertices failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return false;
	}
	static const float white[4] = { 1, 1, 1, 1 };
	static const float color[4] = DEMO_STRIP;
	float extra[2][QUAD_CORNERS][CORNER_FLOATS];
	demo_quad(extra[0], (const float[]){ -0.004f, -1.0f, 0.004f, 1.0f }, white, white);
	demo_quad(extra[1], (const float[]){ -1.0f, 0.92f, 1.0f, 1.0f }, color, color);
	demo_write(extras, extra, sizeof extra);
	return true;
}

// Turned about the upright axis, then tipped towards the eye, which looks along z.
static void turn(float *to, const float *from, float angle)
{
	const float tip = 0.45f;
	const float x = from[0] * cosf(angle) + from[2] * sinf(angle);
	const float z = from[2] * cosf(angle) - from[0] * sinf(angle);
	to[0] = x;
	to[1] = from[1] * cosf(tip) - z * sinf(tip);
	to[2] = from[1] * sinf(tip) + z * cosf(tip);
}

// The faces turned to the eye, into both halves; on the left only a face's first corner has its own paint.
static void make_halves(float (*corners)[HALF_CORNERS][CORNER_FLOATS], float seconds)
{
	faces_shown = 0;
	for (uint32_t f = 0; f < FACES; f++) {
		float turned[TRIANGLE_CORNERS][3];
		float middle[3] = { 0 };
		for (uint32_t c = 0; c < TRIANGLE_CORNERS; c++) {
			turn(turned[c], ball[f][c], seconds * 0.6f);
			for (uint32_t i = 0; i < 3; i++)
				middle[i] += turned[c][i] / TRIANGLE_CORNERS;
		}
		const float width = (turned[1][0] - turned[0][0]) * (turned[2][1] - turned[0][1]) -
			(turned[1][1] - turned[0][1]) * (turned[2][0] - turned[0][0]);
		if (middle[2] <= 0.0f || fabsf(width) < 0.002f)
			continue;
		// The light's over the left shoulder.
		const float lit = -0.5f * middle[0] + 0.6f * middle[1] + 0.62f * middle[2];
		const float light = 0.3f + 0.7f * (lit > 0.0f ? lit : 0.0f);
		for (uint32_t half = 0; half < 2; half++) {
			for (uint32_t c = 0; c < TRIANGLE_CORNERS; c++) {
				const float *const paint = paints[(ball_paints[f] + (half ? 0 : c)) % PAINTS];
				const float corner[CORNER_FLOATS] = { (half ? 0.5f : -0.5f) + radius_x * turned[c][0],
					-0.05f + radius_y * turned[c][1], paint[0] * light, paint[1] * light, paint[2] * light, 1.0f };
				memcpy(corners[half][faces_shown * TRIANGLE_CORNERS + c], corner, sizeof corner);
			}
		}
		faces_shown++;
	}
}

static void draw_with(const XsdkShader *pixel, uint32_t address, uint32_t size_bytes, uint32_t count)
{
	xsdk_gpu_set_shaders(&place, pixel);
	xsdk_built_shader_set_literals(&place_vert);
	xsdk_gpu_set_vertices(0, address, size_bytes);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, count);
}

void demo_draw(float seconds, uint32_t frame)
{
	(void)frame;
	static float corners[2][HALF_CORNERS][CORNER_FLOATS];
	make_halves(corners, seconds);
	// The CPU changes vertices only once the GPU has drawn with them.
	(void)demo_wait();
	demo_write(halves, corners, sizeof corners);
	draw_with(&facet, xsdk_gpu_address(halves), HALF_BYTES, faces_shown * TRIANGLE_CORNERS);
	draw_with(&flat, xsdk_gpu_address(halves) + HALF_BYTES, HALF_BYTES, faces_shown * TRIANGLE_CORNERS);
	draw_with(&flat, xsdk_gpu_address(extras), EXTRA_BYTES, EXTRA_CORNERS);
}

void demo_check(uint32_t address, uint32_t width, uint32_t height, uint32_t frame)
{
	demo_compare_halves(address, width, height, frame);
}
