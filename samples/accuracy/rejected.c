// A triangle turning in each half, each with a vertex shader of its own. Every other second the left one's is given
// layouts that lack an input, which the SDK refuses, and draws on: a refused layout must change nothing. The SDK had
// already written the inputs before the one that's missing.

#include "demo.h"

#include <math.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

#include DEMO_SHADERS

enum {
	TRIANGLE_CORNERS = 3,
	HALF_BYTES = TRIANGLE_CORNERS * CORNER_BYTES,
	EXTRA_CORNERS = 2 * QUAD_CORNERS,
	EXTRA_BYTES = EXTRA_CORNERS * CORNER_BYTES,
};

static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
};
// Each has one input, at a wrong offset, and lacks the other; whichever the shader fetches first, one is refused late.
static const XsdkVertexElement lacking[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 8 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
};

static XsdkShader left;
static XsdkShader right;
static XsdkShader flat;
static volatile uint32_t *halves;
static volatile uint32_t *extras;

static NTSTATUS set_layout(XsdkShader *shader, const XsdkVertexElement *elements, uint32_t count)
{
	return xsdk_shader_set_vertex_layout(shader, elements, count, (const uint32_t[]){ CORNER_BYTES });
}

static NTSTATUS load_vertex(XsdkShader *shader)
{
	const NTSTATUS status = xsdk_shader_load(shader, place_vert.container, place_vert.container_bytes);
	return NT_SUCCESS(status) ? set_layout(shader, layout, 2) : status;
}

bool demo_make(void)
{
	NTSTATUS status = load_vertex(&left);
	if (NT_SUCCESS(status))
		status = load_vertex(&right);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&flat, flat_frag.container, flat_frag.container_bytes);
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

static void turn(float half[TRIANGLE_CORNERS][CORNER_FLOATS], float middle_x, float seconds)
{
	for (uint32_t i = 0; i < TRIANGLE_CORNERS; i++) {
		const float angle = seconds * 1.5f + (float)i * 2.0943951f;
		const float corner[CORNER_FLOATS] = { middle_x + 0.3f * cosf(angle), -0.05f + 0.533f * sinf(angle), i == 0,
			i == 1, i == 2, 1 };
		for (uint32_t j = 0; j < CORNER_FLOATS; j++)
			half[i][j] = corner[j];
	}
}

// As a second starts: refused layouts in the odd ones, and the right one again in the even.
static void change_layout(uint32_t second)
{
	if (second % 2 == 0) {
		(void)set_layout(&left, layout, 2);
		return;
	}
	for (uint32_t i = 0; i < sizeof lacking / sizeof lacking[0]; i++) {
		if (NT_SUCCESS(set_layout(&left, &lacking[i], 1)))
			xsdk_log_write("%s: a layout that lacks an input was taken", DEMO_NAME);
	}
}

static void draw_with(const XsdkShader *vertex, uint32_t address, uint32_t size_bytes, uint32_t count)
{
	xsdk_gpu_set_shaders(vertex, &flat);
	xsdk_built_shader_set_literals(&place_vert);
	xsdk_built_shader_set_literals(&flat_frag);
	xsdk_gpu_set_vertices(0, address, size_bytes);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, count);
}

void demo_draw(float seconds, uint32_t frame)
{
	float corners[2][TRIANGLE_CORNERS][CORNER_FLOATS];
	turn(corners[0], -0.5f, seconds);
	turn(corners[1], 0.5f, seconds);
	// The CPU changes vertices and code only once the GPU has drawn with them.
	(void)demo_wait();
	demo_write(halves, corners, sizeof corners);
	if (frame % DEMO_FRAMES_A_SECOND == 0)
		change_layout(frame / DEMO_FRAMES_A_SECOND);
	draw_with(&left, xsdk_gpu_address(halves), HALF_BYTES, TRIANGLE_CORNERS);
	draw_with(&right, xsdk_gpu_address(halves) + HALF_BYTES, HALF_BYTES, TRIANGLE_CORNERS);
	draw_with(&right, xsdk_gpu_address(extras), EXTRA_BYTES, EXTRA_CORNERS);
}

void demo_check(uint32_t address, uint32_t width, uint32_t height, uint32_t frame)
{
	demo_compare_halves(address, width, height, frame);
}
