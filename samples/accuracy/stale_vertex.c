// Two triangles turning in each half. On the right each has a vertex shader of its own. On the left one shader draws
// both, patched between them to read the other's corners: a GPU that kept the old code draws the upper one twice. With
// DEMO_RECORDED the left ones are two runs of one recording.

#include "demo.h"

#include <math.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

#include DEMO_SHADERS

enum {
	TRIANGLE_CORNERS = 3,
	// The upper triangle's x and y, the lower one's, then a colour.
	VERTEX_FLOATS = 8,
	STRIDE_BYTES = VERTEX_FLOATS * 4,
	LOWER_OFFSET_BYTES = 8,
	COLOR_OFFSET_BYTES = 16,
	HALF_BYTES = TRIANGLE_CORNERS * STRIDE_BYTES,
	STRIP_BYTES = QUAD_CORNERS * CORNER_BYTES,
	RECORDING_DWORDS = 256,
};

static const XsdkVertexElement upper[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = COLOR_OFFSET_BYTES },
};
static const XsdkVertexElement lower[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = LOWER_OFFSET_BYTES },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = COLOR_OFFSET_BYTES },
};
static const XsdkVertexElement strip_layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
};

static XsdkShader patched;
static XsdkShader upper_own;
static XsdkShader lower_own;
static XsdkShader strip_own;
static XsdkShader flat;
static volatile uint32_t *vertices;
static volatile uint32_t *strip_vertices;
#ifdef DEMO_RECORDED
static XsdkCommandBuffer recording;
#endif

static NTSTATUS read_as(XsdkShader *shader, const XsdkVertexElement *layout, uint32_t stride_bytes)
{
	return xsdk_shader_set_vertex_layout(shader, layout, 2, (const uint32_t[]){ stride_bytes });
}

static NTSTATUS load_as(XsdkShader *shader, const XsdkVertexElement *layout, uint32_t stride_bytes)
{
	const NTSTATUS status = xsdk_shader_load(shader, place_vert.container, place_vert.container_bytes);
	return NT_SUCCESS(status) ? read_as(shader, layout, stride_bytes) : status;
}

static void draw(const XsdkShader *vertex, uint32_t count)
{
	xsdk_gpu_set_shaders(vertex, &flat);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, count);
}

static void draw_patched(void)
{
#ifdef DEMO_RECORDED
	xsdk_gpu_execute(&recording);
#else
	draw(&patched, TRIANGLE_CORNERS);
#endif
}

bool demo_make(void)
{
	NTSTATUS status = load_as(&patched, upper, STRIDE_BYTES);
	if (NT_SUCCESS(status))
		status = load_as(&upper_own, upper, STRIDE_BYTES);
	if (NT_SUCCESS(status))
		status = load_as(&lower_own, lower, STRIDE_BYTES);
	if (NT_SUCCESS(status))
		status = load_as(&strip_own, strip_layout, CORNER_BYTES);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&flat, flat_frag.container, flat_frag.container_bytes);
	vertices = xsdk_gpu_alloc(2 * HALF_BYTES);
	strip_vertices = xsdk_gpu_alloc(STRIP_BYTES);
	if (!NT_SUCCESS(status) || !vertices || !strip_vertices) {
		xsdk_log_write("%s: making the shaders and vertices failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return false;
	}
#ifdef DEMO_RECORDED
	status = xsdk_gpu_command_buffer_create(&recording, RECORDING_DWORDS);
	if (NT_SUCCESS(status)) {
		xsdk_gpu_record_begin(&recording);
		draw(&patched, TRIANGLE_CORNERS);
		status = xsdk_gpu_record_end();
	}
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("%s: recording the triangle failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return false;
	}
#endif
	static const float color[4] = DEMO_STRIP;
	float corners[QUAD_CORNERS][CORNER_FLOATS];
	demo_quad(corners, (const float[]){ -1.0f, 0.92f, 1.0f, 1.0f }, color, color);
	demo_write(strip_vertices, corners, sizeof corners);
	return true;
}

// Both triangles' corners in one half, the upper one turning one way and the lower one the other.
static void turn(float half[TRIANGLE_CORNERS][VERTEX_FLOATS], float middle_x, float seconds)
{
	for (uint32_t i = 0; i < TRIANGLE_CORNERS; i++) {
		const float angle = seconds * 1.5f + (float)i * 2.0943951f;
		const float corner[VERTEX_FLOATS] = { middle_x + 0.2f * cosf(angle), 0.42f + 0.36f * sinf(angle),
			middle_x + 0.2f * cosf(-angle), -0.48f + 0.36f * sinf(-angle), i == 0, i == 1, i == 2, 1 };
		for (uint32_t j = 0; j < VERTEX_FLOATS; j++)
			half[i][j] = corner[j];
	}
}

void demo_draw(float seconds, uint32_t frame)
{
	(void)frame;
	const uint32_t left = xsdk_gpu_address(vertices);
	const uint32_t right = left + HALF_BYTES;
	float corners[2][TRIANGLE_CORNERS][VERTEX_FLOATS];
	turn(corners[0], -0.5f, seconds);
	turn(corners[1], 0.5f, seconds);
	// The CPU changes vertices and code only once the GPU has drawn with them.
	(void)demo_wait();
	demo_write(vertices, corners, sizeof corners);
	// Set once for both: with it set again between them the GPU drew the new code unasked, hiding the fault
	// (results/2027-01-01-gpu-accuracy/README.md).
	xsdk_gpu_set_vertices(0, left, HALF_BYTES);
	(void)read_as(&patched, upper, STRIDE_BYTES);
	draw_patched();
	(void)demo_wait();
	(void)read_as(&patched, lower, STRIDE_BYTES);
	draw_patched();
	xsdk_gpu_set_vertices(0, right, HALF_BYTES);
	draw(&upper_own, TRIANGLE_CORNERS);
	draw(&lower_own, TRIANGLE_CORNERS);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(strip_vertices), STRIP_BYTES);
	draw(&strip_own, QUAD_CORNERS);
}

void demo_check(uint32_t address, uint32_t width, uint32_t height, uint32_t frame)
{
	demo_compare_halves(address, width, height, frame);
}
