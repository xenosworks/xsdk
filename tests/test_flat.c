#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "tests.h"
#include "tiled_index.h"
#include "xsc_shaders.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

// Flat inputs: vk_flat.frag draws red and green from a flat input and blue from a blended one, each corner with a red
// of its own, so a flat triangle is one red and its red names the corner it came from. SQ_INTERPOLATOR_CNTL's
// param_shade, which Xenia doesn't read, so these fail there (xenia:src/xenia/gpu/registers.h:247).

enum {
	WIDTH = 128,
	HEIGHT = 64,
	CORNERS = 6,
	MAX_TRIANGLES = 4,
	TRIANGLE_CORNERS = 3,
	SAMPLES = 4,
	VERTEX_FLOATS = 8,
	VERTEX_BYTES = VERTEX_FLOATS * 4,
	VALUE_BYTES = 16,
	FENCE_TIMEOUT_MS = 1000,
	// A corner's red, 40 a corner from 40.
	RED_STEP = 40,
	// A colour converts once on the way to the 8-bit target, and a blended one moves over a pixel.
	FLAT_TOLERANCE = 1,
	BLEND_TOLERANCE = 6,
	CLEAR_ARGB = 0xFF000000,
	NO_CORNER = CORNERS,
};

typedef struct {
	const char *name;
	uint32_t primitive;
	float places[CORNERS][2];
	uint32_t triangle_count;
	// Each triangle's corners in the order Direct3D and Vulkan count them, the first the one they take flat.
	uint8_t triangles[MAX_TRIANGLES][TRIANGLE_CORNERS];
} Shape;

// Places across and down, 0 to 1. A strip's first corner is its own; a fan's is the one after the corner all share.
static const Shape shapes[] = {
	{ .name = "list",
		.primitive = XSDK_PRIMITIVE_TRIANGLE_LIST,
		.places = { { 0.05f, 0.05f }, { 0.45f, 0.05f }, { 0.05f, 0.95f }, { 0.95f, 0.95f }, { 0.55f, 0.95f },
			{ 0.95f, 0.05f } },
		.triangle_count = 2,
		.triangles = { { 0, 1, 2 }, { 3, 4, 5 } } },
	{ .name = "strip",
		.primitive = XSDK_PRIMITIVE_TRIANGLE_STRIP,
		.places = { { 0.05f, 0.05f }, { 0.05f, 0.95f }, { 0.45f, 0.05f }, { 0.45f, 0.95f }, { 0.95f, 0.05f },
			{ 0.95f, 0.95f } },
		.triangle_count = 4,
		.triangles = { { 0, 1, 2 }, { 1, 2, 3 }, { 2, 3, 4 }, { 3, 4, 5 } } },
	{ .name = "fan",
		.primitive = XSDK_PRIMITIVE_TRIANGLE_FAN,
		.places = { { 0.5f, 0.95f }, { 0.05f, 0.95f }, { 0.05f, 0.05f }, { 0.5f, 0.05f }, { 0.95f, 0.05f },
			{ 0.95f, 0.95f } },
		.triangle_count = 4,
		.triangles = { { 1, 2, 0 }, { 2, 3, 0 }, { 3, 4, 0 }, { 4, 5, 0 } } },
};

enum {
	SHAPES = sizeof shapes / sizeof shapes[0],
};

// Places in a triangle, as shares of its corners: its middle, then near each corner.
static const float samples[SAMPLES][TRIANGLE_CORNERS] = {
	{ 0.34f, 0.33f, 0.33f },
	{ 0.7f, 0.15f, 0.15f },
	{ 0.15f, 0.7f, 0.15f },
	{ 0.15f, 0.15f, 0.7f },
};

typedef struct {
	XsdkShader vertex;
	XsdkShader flat;
	XsdkShader blended;
	volatile uint32_t *vertices;
	volatile uint32_t *pixels;
} Scene;

static uint32_t corner_red(uint32_t corner)
{
	return RED_STEP * (corner + 1);
}

static uint32_t apart(uint32_t a, uint32_t b)
{
	return a > b ? a - b : b - a;
}

static NTSTATUS load(XsdkShader *shader, const char *name)
{
	for (size_t i = 0; i < sizeof xsc_test_shaders / sizeof xsc_test_shaders[0]; i++) {
		const XscTestShader *const s = &xsc_test_shaders[i];
		if (!strcmp(s->name, name))
			return xsdk_shader_load(shader, s->container, (uint32_t)(s->container_words * 4));
	}
	return STATUS_NO_MEMORY;
}

static bool load_shaders(Scene *s)
{
	static const XsdkVertexElement layout[] = {
		{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4 },
		{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = VALUE_BYTES },
	};
	return NT_SUCCESS(load(&s->vertex, "vk_flat.vert")) && NT_SUCCESS(load(&s->flat, "vk_flat.frag")) &&
		NT_SUCCESS(load(&s->blended, "vk_flat_none.frag")) &&
		NT_SUCCESS(xsdk_shader_set_vertex_layout(&s->vertex, layout, 2, (const uint32_t[]){ VERTEX_BYTES }));
}

// A corner's place in the target and its value: its own red, green the rest of it, and blue how far across it is.
static void upload(const Scene *s)
{
	float corners[SHAPES][CORNERS][VERTEX_FLOATS];
	for (uint32_t i = 0; i < SHAPES; i++) {
		for (uint32_t c = 0; c < CORNERS; c++) {
			const float *const place = shapes[i].places[c];
			const float red = (float)corner_red(c) / 255.0f;
			const float corner[VERTEX_FLOATS] = { 2.0f * place[0] - 1.0f, 1.0f - 2.0f * place[1], 0.0f, 1.0f, red,
				1.0f - red, place[0], 1.0f };
			memcpy(corners[i][c], corner, sizeof corner);
		}
	}
	uint32_t words[sizeof corners / 4];
	memcpy(words, corners, sizeof corners);
	for (uint32_t i = 0; i < sizeof corners / 4; i++)
		s->vertices[i] = words[i];
	__asm__ volatile("sync" ::: "memory");
	xsdk_gpu_invalidate(xsdk_gpu_address(s->vertices), sizeof corners);
}

static void queue_shape(const Scene *s, const XsdkShader *pixel, uint32_t shape)
{
	const uint32_t shape_bytes = CORNERS * VERTEX_BYTES;
	xsdk_gpu_set_shaders(&s->vertex, pixel);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(s->vertices) + shape * shape_bytes, shape_bytes);
	xsdk_gpu_draw(shapes[shape].primitive,
		shapes[shape].primitive == XSDK_PRIMITIVE_TRIANGLE_LIST ? shapes[shape].triangle_count * TRIANGLE_CORNERS
																: CORNERS);
}

// Draws a shape with the flat shader, or with the blended one right after the flat one, over the same pixels.
static bool draw_shape(const Scene *s, uint32_t shape, bool flat)
{
	xsdk_gpu_set_target(WIDTH, HEIGHT);
	queue_shape(s, &s->flat, shape);
	if (!flat)
		queue_shape(s, &s->blended, shape);
	xsdk_gpu_resolve(xsdk_gpu_address(s->pixels), WIDTH, HEIGHT, CLEAR_ARGB);
	return NT_SUCCESS(xsdk_gpu_wait(xsdk_gpu_fence(), FENCE_TIMEOUT_MS));
}

// The pixel at a sample of a triangle, its bytes blue, green, red, alpha from the top (docs/HARDWARE.md), and the red
// and blue there if they're blended.
static uint32_t sample_pixel(
	const Scene *s, const Shape *shape, uint32_t triangle, uint32_t sample, uint32_t *red, uint32_t *blue)
{
	float x = 0.0f;
	float y = 0.0f;
	float blended_red = 0.0f;
	for (uint32_t i = 0; i < TRIANGLE_CORNERS; i++) {
		const uint32_t corner = shape->triangles[triangle][i];
		x += samples[sample][i] * shape->places[corner][0];
		y += samples[sample][i] * shape->places[corner][1];
		blended_red += samples[sample][i] * (float)corner_red(corner);
	}
	*red = (uint32_t)(blended_red + 0.5f);
	*blue = (uint32_t)(x * 255.0f + 0.5f);
	return s->pixels[tiled_index((uint32_t)(x * WIDTH), (uint32_t)(y * HEIGHT), WIDTH)];
}

static uint32_t red_of(uint32_t pixel)
{
	return pixel >> 8 & 0xFF;
}

// The corner whose red and green every sample of a triangle has, or NO_CORNER, logged.
static uint32_t held_corner(const Scene *s, const Shape *shape, uint32_t triangle)
{
	uint32_t held[SAMPLES];
	uint32_t corner = NO_CORNER;
	for (uint32_t i = 0; i < SAMPLES; i++) {
		uint32_t red, blue;
		held[i] = sample_pixel(s, shape, triangle, i, &red, &blue);
	}
	for (uint32_t i = 0; i < TRIANGLE_CORNERS; i++) {
		const uint32_t want = corner_red(shape->triangles[triangle][i]);
		bool all = true;
		for (uint32_t j = 0; j < SAMPLES; j++)
			all = all && apart(red_of(held[j]), want) <= FLAT_TOLERANCE &&
				apart(held[j] >> 16 & 0xFF, 255 - want) <= FLAT_TOLERANCE;
		corner = all ? i : corner;
	}
	if (corner == NO_CORNER)
		xsdk_log_write("flat: %s: triangle %u isn't one corner's colour: %08X, near its corners %08X %08X %08X",
			shape->name, (unsigned)triangle, (unsigned)held[0], (unsigned)held[1], (unsigned)held[2],
			(unsigned)held[3]);
	else
		xsdk_log_write("flat: %s: triangle %u is its corner %u's colour, vertex %u", shape->name, (unsigned)triangle,
			(unsigned)corner, (unsigned)shape->triangles[triangle][corner]);
	return corner;
}

// Whether every triangle of a shape is one corner's colour, and whether that's always its first.
static bool is_flat(const Scene *s, uint32_t shape, bool *first)
{
	bool flat = draw_shape(s, shape, true);
	*first = flat;
	for (uint32_t t = 0; flat && t < shapes[shape].triangle_count; t++) {
		const uint32_t corner = held_corner(s, &shapes[shape], t);
		flat = corner != NO_CORNER;
		*first = *first && corner == 0;
	}
	return flat;
}

// Whether blue, and red too if asked, blend between the corners at every sample of the shape just drawn.
static bool blends(const Scene *s, uint32_t shape, bool with_red)
{
	for (uint32_t t = 0; t < shapes[shape].triangle_count; t++) {
		for (uint32_t i = 0; i < SAMPLES; i++) {
			uint32_t red, blue;
			const uint32_t pixel = sample_pixel(s, &shapes[shape], t, i, &red, &blue);
			if (apart(pixel >> 24, blue) <= BLEND_TOLERANCE &&
				(!with_red || apart(red_of(pixel), red) <= BLEND_TOLERANCE))
				continue;
			xsdk_log_write("flat: %s: triangle %u sample %u: %08X, not red %u and blue %u blended", shapes[shape].name,
				(unsigned)t, (unsigned)i, (unsigned)pixel, (unsigned)red, (unsigned)blue);
			return false;
		}
	}
	return true;
}

static void run(const Scene *s)
{
	// eDRAM starts as whatever the last test left; this clears it.
	xsdk_gpu_set_target(WIDTH, HEIGHT);
	xsdk_gpu_resolve(xsdk_gpu_address(s->pixels), WIDTH, HEIGHT, CLEAR_ARGB);
	bool first[SHAPES];
	check("flat: each triangle of a list is one corner's colour", is_flat(s, 0, &first[0]));
	check("flat: a list's triangles take their first corner's", first[0]);
	check("flat: an input beside a flat one is still blended", blends(s, 0, false));
	check("flat: each triangle of a strip is one corner's colour", is_flat(s, 1, &first[1]));
	check("flat: each triangle of a fan is one corner's colour", is_flat(s, 2, &first[2]));
	xsdk_log_write("flat: strips take their triangles' first corners: %s; fans: %s", first[1] ? "yes" : "no",
		first[2] ? "yes" : "no");
	check("flat: a shader without flat blends, drawn after one with it", draw_shape(s, 0, false) && blends(s, 0, true));
}

void test_flat(void)
{
	const NTSTATUS status = xsdk_gpu_open();
	check("flat: GPU open", NT_SUCCESS(status));
	if (!NT_SUCCESS(status))
		return;
	Scene s = { .vertices = xsdk_gpu_alloc(SHAPES * CORNERS * VERTEX_BYTES),
		.pixels = xsdk_gpu_alloc(xsdk_gpu_resolve_bytes(WIDTH, HEIGHT)) };
	const bool made = s.vertices && s.pixels && load_shaders(&s);
	check("flat: buffers and shaders", made);
	if (made) {
		upload(&s);
		run(&s);
	}
	(void)xsdk_gpu_wait(xsdk_gpu_fence(), FENCE_TIMEOUT_MS);
	xsdk_shader_free(&s.blended);
	xsdk_shader_free(&s.flat);
	xsdk_shader_free(&s.vertex);
	xsdk_gpu_free(s.pixels);
	xsdk_gpu_free(s.vertices);
	check("flat: GPU close", NT_SUCCESS(xsdk_gpu_close()));
}
