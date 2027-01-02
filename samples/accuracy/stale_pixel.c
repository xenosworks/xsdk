// Three pulsing squares down each half, red, green and blue, trading places each second. On the right each has a pixel
// shader of its own. On the left one place in memory holds them in turn: after each square its shader is freed and the
// next colour's loaded where it was. A GPU that kept the old code draws all three in the first one's colour.

#include "demo.h"

#include <math.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

#include DEMO_SHADERS

enum {
	COLORS = 3,
	QUAD_BYTES = QUAD_CORNERS * CORNER_BYTES,
};

static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
};
static const XsdkBuiltShader *const colors[COLORS] = { &red_frag, &green_frag, &blue_frag };

static XsdkShader slide;
static XsdkShader pixel;
static XsdkShader own[COLORS];
static XsdkShader flat;
static bool moved;
static volatile uint32_t *square;
static volatile uint32_t *strip;

static NTSTATUS load(XsdkShader *shader, const XsdkBuiltShader *built)
{
	return xsdk_shader_load(shader, built->container, built->container_bytes);
}

bool demo_make(void)
{
	NTSTATUS status = load(&slide, &slide_vert);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(
			&slide, layout, sizeof layout / sizeof layout[0], (const uint32_t[]){ CORNER_BYTES });
	if (NT_SUCCESS(status))
		status = load(&pixel, colors[0]);
	for (uint32_t i = 0; i < COLORS && NT_SUCCESS(status); i++)
		status = load(&own[i], colors[i]);
	if (NT_SUCCESS(status))
		status = load(&flat, &flat_frag);
	square = xsdk_gpu_alloc(QUAD_BYTES);
	strip = xsdk_gpu_alloc(QUAD_BYTES);
	if (!NT_SUCCESS(status) || !square || !strip) {
		xsdk_log_write("%s: making the shaders and vertices failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return false;
	}
	static const float color[4] = DEMO_STRIP;
	float corners[QUAD_CORNERS][CORNER_FLOATS];
	demo_quad(corners, (const float[]){ -1.0f, 0.92f, 1.0f, 1.0f }, color, color);
	demo_write(strip, corners, sizeof corners);
	return true;
}

static void change_color(uint32_t color)
{
	const uint32_t before = pixel.address;
	xsdk_shader_free(&pixel);
	const NTSTATUS status = load(&pixel, colors[color]);
	if (!NT_SUCCESS(status))
		xsdk_log_write("%s: xsdk_shader_load failed: 0x%08X", DEMO_NAME, (unsigned)status);
	moved = moved || pixel.address != before;
}

static void draw_at(float x, float y, const XsdkShader *shader)
{
	xsdk_gpu_set_vertex_constants(SLIDE_VERT_PUSH, (const float[]){ x, y, 0, 0 }, 1);
	xsdk_gpu_set_shaders(&slide, shader);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, QUAD_CORNERS);
}

void demo_draw(float seconds, uint32_t frame)
{
	static const float middles[COLORS] = { 0.58f, 0.0f, -0.58f };
	static const float lit[4] = { 1.0f, 0.25f, 0.2f, 1.0f };
	const float height = 0.22f + 0.05f * sinf(seconds * 3.0f);
	const float width = height * 9.0f / 16.0f;
	float corners[QUAD_CORNERS][CORNER_FLOATS];
	demo_quad(corners, (const float[]){ -width, -height, width, height }, lit, lit);
	// The CPU changes vertices and code only once the GPU has drawn with them.
	(void)demo_wait();
	demo_write(square, corners, sizeof corners);
	// Set once for all: with it set again between them the GPU drew the new code unasked, hiding the fault
	// (results/2027-01-01-gpu-accuracy/README.md).
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(square), QUAD_BYTES);
	const uint32_t first = frame / DEMO_FRAMES_A_SECOND;
	for (uint32_t i = 0; i < COLORS; i++) {
		(void)demo_wait();
		change_color((first + i) % COLORS);
		if (!pixel.microcode)
			return;
		draw_at(-0.5f, middles[i], &pixel);
	}
	for (uint32_t i = 0; i < COLORS; i++)
		draw_at(0.5f, middles[i], &own[(first + i) % COLORS]);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(strip), QUAD_BYTES);
	draw_at(0.0f, 0.0f, &flat);
}

void demo_check(uint32_t address, uint32_t width, uint32_t height, uint32_t frame)
{
	demo_compare_halves(address, width, height, frame);
	if (moved)
		xsdk_log_write("%s: a new shader wasn't where the old one was, so this shows nothing", DEMO_NAME);
}
