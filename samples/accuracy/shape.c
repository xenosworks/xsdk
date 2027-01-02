// One animated picture drawn twice: on the left with the GLSL the compiler got wrong, on the right with GLSL it always
// got right (shaders/<demo>.frag.in, and <demo>.vert.in for a demo of its own vertex shaders). With DEMO_REFUSED the
// compiler doesn't take the left one, so that half stays empty.

#include "demo.h"

#include <string.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

#include DEMO_SHADERS

#ifndef DEMO_OWN_VERTEX
#define shape_vert    strip_vert
#define expected_vert strip_vert
#endif

enum {
	// Each half is strips side by side, each with a number of its own.
	STRIPS = 4,
	STRIP_CORNERS = STRIPS * QUAD_CORNERS,
	STRIP_CORNER_FLOATS = CORNER_FLOATS + 1,
	STRIP_CORNER_BYTES = STRIP_CORNER_FLOATS * 4,
	HALF_BYTES = STRIP_CORNERS * STRIP_CORNER_BYTES,
	// The line between the halves, and the bar at the top.
	EXTRA_CORNERS = 2 * QUAD_CORNERS,
	EXTRA_BYTES = EXTRA_CORNERS * CORNER_BYTES,
};

// The GPU's integers are floats, so a strip's number is one.
static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
	{ .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT1, .offset_bytes = CORNER_BYTES },
};

typedef struct {
	const XsdkBuiltShader *built_vertex;
	const XsdkBuiltShader *built_pixel;
	uint32_t push;
	XsdkShader vertex;
	XsdkShader pixel;
} Half;

static Half half_shaders[] = {
	{ .built_vertex = &expected_vert, .built_pixel = &expected_frag, .push = EXPECTED_FRAG_PUSH },
#ifndef DEMO_REFUSED
	{ .built_vertex = &shape_vert, .built_pixel = &shape_frag, .push = SHAPE_FRAG_PUSH },
#endif
};
static XsdkShader place;
static XsdkShader flat;
static volatile uint32_t *halves;
static volatile uint32_t *extras;

static NTSTATUS load(XsdkShader *shader, const XsdkBuiltShader *built)
{
	return xsdk_shader_load(shader, built->container, built->container_bytes);
}

static NTSTATUS load_shaders(void)
{
	NTSTATUS status = load(&place, &place_vert);
	if (NT_SUCCESS(status))
		status = load(&flat, &flat_frag);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(&place, layout, 2, (const uint32_t[]){ CORNER_BYTES });
	for (uint32_t i = 0; i < sizeof half_shaders / sizeof half_shaders[0]; i++) {
		Half *const half = &half_shaders[i];
		if (NT_SUCCESS(status))
			status = load(&half->vertex, half->built_vertex);
		if (NT_SUCCESS(status))
			status = load(&half->pixel, half->built_pixel);
		if (NT_SUCCESS(status))
			status = xsdk_shader_set_vertex_layout(&half->vertex, layout, 3, (const uint32_t[]){ STRIP_CORNER_BYTES });
	}
	return status;
}

// A half from left on, 8 across to 9 up; its places' z and w run 0 to 1, as a packed varying's other half does.
static void make_half(float (*out)[STRIP_CORNER_FLOATS], float left)
{
	for (uint32_t i = 0; i < STRIPS; i++) {
		const float start = (float)i / STRIPS;
		const float end = (float)(i + 1) / STRIPS;
		const float bounds[4] = { left + start, -1.0f, left + end, 1.0f };
		const float low[4] = { (2.0f * start - 1.0f) * 8.0f / 9.0f, -1.0f, start, 0.0f };
		const float high[4] = { (2.0f * end - 1.0f) * 8.0f / 9.0f, 1.0f, end, 1.0f };
		float corners[QUAD_CORNERS][CORNER_FLOATS];
		demo_quad(corners, bounds, low, high);
		for (uint32_t c = 0; c < QUAD_CORNERS; c++) {
			float *const corner = out[i * QUAD_CORNERS + c];
			memcpy(corner, corners[c], sizeof corners[c]);
			corner[CORNER_FLOATS] = (float)i;
		}
	}
}

bool demo_make(void)
{
	const NTSTATUS status = load_shaders();
	halves = xsdk_gpu_alloc(2 * HALF_BYTES);
	extras = xsdk_gpu_alloc(EXTRA_BYTES);
	if (!NT_SUCCESS(status) || !halves || !extras) {
		xsdk_log_write("%s: making the shaders and vertices failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return false;
	}
	float corners[2][STRIP_CORNERS][STRIP_CORNER_FLOATS];
	make_half(corners[0], 0.0f);
	make_half(corners[1], -1.0f);
	demo_write(halves, corners, sizeof corners);
	static const float white[4] = { 1, 1, 1, 1 };
	static const float color[4] = DEMO_STRIP;
	float extra[2][QUAD_CORNERS][CORNER_FLOATS];
	demo_quad(extra[0], (const float[]){ -0.004f, -1.0f, 0.004f, 1.0f }, white, white);
	demo_quad(extra[1], (const float[]){ -1.0f, 0.92f, 1.0f, 1.0f }, color, color);
	demo_write(extras, extra, sizeof extra);
	return true;
}

static void draw_half(const Half *half, uint32_t address, float seconds)
{
	xsdk_gpu_set_shaders(&half->vertex, &half->pixel);
	xsdk_built_shader_set_literals(half->built_vertex);
	xsdk_built_shader_set_literals(half->built_pixel);
	xsdk_gpu_set_pixel_constants(half->push, (const float[]){ seconds, 0, 0, 0 }, 1);
	xsdk_gpu_set_vertices(0, address, HALF_BYTES);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, STRIP_CORNERS);
}

void demo_draw(float seconds, uint32_t frame)
{
	(void)frame;
	// The right half's corners come first, as its shaders do.
	for (uint32_t i = 0; i < sizeof half_shaders / sizeof half_shaders[0]; i++)
		draw_half(&half_shaders[i], xsdk_gpu_address(halves) + i * HALF_BYTES, seconds);
	xsdk_gpu_set_shaders(&place, &flat);
	xsdk_built_shader_set_literals(&place_vert);
	xsdk_built_shader_set_literals(&flat_frag);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(extras), EXTRA_BYTES);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, EXTRA_CORNERS);
}

void demo_check(uint32_t address, uint32_t width, uint32_t height, uint32_t frame)
{
	demo_compare_halves(address, width, height, frame);
}
