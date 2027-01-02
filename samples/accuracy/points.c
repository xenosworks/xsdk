// A row of points bouncing in each half, their sizes pulsing. Both halves' vertex shaders give gl_PointSize; the left
// one's has an if/else too, beside which the compiler lost the size, so its points were 1 pixel wide.

#include "demo.h"

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

#include DEMO_SHADERS

enum {
	POINTS = 6,
	HALF_BYTES = POINTS * CORNER_BYTES,
	EXTRA_CORNERS = 2 * QUAD_CORNERS,
	EXTRA_BYTES = EXTRA_CORNERS * CORNER_BYTES,
};

static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
};

static XsdkShader shape;
static XsdkShader expected;
static XsdkShader place;
static XsdkShader flat;
static volatile uint32_t *halves;
static volatile uint32_t *extras;

static NTSTATUS load_vertex(XsdkShader *shader, const XsdkBuiltShader *built)
{
	const NTSTATUS status = xsdk_shader_load(shader, built->container, built->container_bytes);
	return NT_SUCCESS(status) ? xsdk_shader_set_vertex_layout(shader, layout, 2, (const uint32_t[]){ CORNER_BYTES })
							  : status;
}

bool demo_make(void)
{
	NTSTATUS status = load_vertex(&shape, &shape_vert);
	if (NT_SUCCESS(status))
		status = load_vertex(&expected, &expected_vert);
	if (NT_SUCCESS(status))
		status = load_vertex(&place, &place_vert);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&flat, flat_frag.container, flat_frag.container_bytes);
	halves = xsdk_gpu_alloc(2 * HALF_BYTES);
	extras = xsdk_gpu_alloc(EXTRA_BYTES);
	if (!NT_SUCCESS(status) || !halves || !extras) {
		xsdk_log_write("%s: making the shaders and vertices failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return false;
	}
	float points[2][POINTS][CORNER_FLOATS];
	for (uint32_t half = 0; half < 2; half++) {
		for (uint32_t i = 0; i < POINTS; i++) {
			const float x = (float)half - 1.0f + ((float)i + 0.5f) / POINTS;
			// The place's x is how far the point is behind the first.
			const float corner[CORNER_FLOATS] = { x, -0.05f, (float)i * 0.9f, 0, 0, 0 };
			for (uint32_t j = 0; j < CORNER_FLOATS; j++)
				points[half][i][j] = corner[j];
		}
	}
	demo_write(halves, points, sizeof points);
	static const float white[4] = { 1, 1, 1, 1 };
	static const float color[4] = DEMO_STRIP;
	float extra[2][QUAD_CORNERS][CORNER_FLOATS];
	demo_quad(extra[0], (const float[]){ -0.004f, -1.0f, 0.004f, 1.0f }, white, white);
	demo_quad(extra[1], (const float[]){ -1.0f, 0.92f, 1.0f, 1.0f }, color, color);
	demo_write(extras, extra, sizeof extra);
	return true;
}

static void draw_half(
	const XsdkShader *vertex, const XsdkBuiltShader *built, uint32_t push, uint32_t half, float seconds)
{
	xsdk_gpu_set_shaders(vertex, &flat);
	xsdk_built_shader_set_literals(built);
	xsdk_built_shader_set_literals(&flat_frag);
	xsdk_gpu_set_vertex_constants(push, (const float[]){ seconds, 0, 0, 0 }, 1);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(halves) + half * HALF_BYTES, HALF_BYTES);
	xsdk_gpu_draw(XSDK_PRIMITIVE_POINT_LIST, POINTS);
}

void demo_draw(float seconds, uint32_t frame)
{
	(void)frame;
	draw_half(&shape, &shape_vert, SHAPE_VERT_PUSH, 0, seconds);
	draw_half(&expected, &expected_vert, EXPECTED_VERT_PUSH, 1, seconds);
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
