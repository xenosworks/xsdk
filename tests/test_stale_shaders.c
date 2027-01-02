#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "constant_shaders.h"
#include "microcode_shaders.h"
#include "tests.h"
#include "tiled_index.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"

// Microcode changed where it lies, then drawn with again before any resolve: the GPU must draw the new code, not what
// it fetched from that address before. Each round draws one cell, waits, changes the shader and draws the other. Xenia
// reads microcode at every load (xenia:src/xenia/gpu/command_processor.cc, ExecutePacketType3_IM_LOAD), so these pass
// there whether or not the GPU is told of the change.

enum {
	CELL = 64,
	WIDTH = 2 * CELL,
	HEIGHT = CELL,
	ROUNDS = 8,
	// The unrelated shader's case changes shaders this many times a round, with no wait.
	UNRELATED_PAIRS = 32,
	FENCE_TIMEOUT_MS = 1000,
	COMMAND_DWORDS = 256,
	QUAD_VERTICES = 6,
	POSITION_BYTES = 16,
	STRIDE_BYTES = 2 * POSITION_BYTES,
	CHANNEL_TOLERANCE = 1,
	CLEAR_ARGB = 0xFF202020,
	FIRST_ARGB = 0xFFE04020,
	SECOND_ARGB = 0xFF2060E0,
	// constant_vertex_shader places the unit square with c0 and c1 (tools/gen_constant_shaders.py).
	VERTEX_CONSTANTS = 3,
	PIXEL_CONSTANTS = 2,
};

// A vertex's two positions, the second a cell further right.
static const float square[QUAD_VERTICES][STRIDE_BYTES / 4] = {
	{ 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f },
	{ 1.0f, 0.0f, 0.0f, 1.0f, 2.0f, 0.0f, 0.0f, 1.0f },
	{ 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f },
	{ 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f },
	{ 1.0f, 0.0f, 0.0f, 1.0f, 2.0f, 0.0f, 0.0f, 1.0f },
	{ 1.0f, 1.0f, 0.0f, 1.0f, 2.0f, 1.0f, 0.0f, 1.0f },
};

static XsdkShader vertex_shader;
// Reads constant 0.
static XsdkShader pixel_shader;
static XsdkCommandBuffer recording;
static uint32_t containers[PIXEL_CONSTANTS][sizeof microcode_pixel_shader / 4];
static uint32_t rounds_reused;

// Draws a round: FIRST_ARGB in the left cell, SECOND_ARGB in the right. False if something other than drawing failed.
typedef struct {
	const char *name;
	bool (*draw)(void);
	// The cells' colours if the second draw ran the code from before the change.
	uint32_t old_left;
	uint32_t old_right;
} Case;

static bool wait_idle(void)
{
	return NT_SUCCESS(xsdk_gpu_wait(xsdk_gpu_fence(), FENCE_TIMEOUT_MS));
}

static bool set_position(uint32_t cell)
{
	const XsdkVertexElement position = {
		.usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = cell * POSITION_BYTES
	};
	return NT_SUCCESS(xsdk_shader_set_vertex_layout(&vertex_shader, &position, 1, (const uint32_t[]){ STRIDE_BYTES }));
}

// microcode_pixel_shader reading this constant, as test_microcode's do.
static bool load_pixel_shader(XsdkShader *shader, uint32_t constant)
{
	uint32_t *const container = containers[constant];
	memcpy(container, microcode_pixel_shader, sizeof microcode_pixel_shader);
	uint32_t *const source = &container[MICROCODE_SOURCE_DWORD];
	*source = (*source & ~(0xFFu << MICROCODE_SRC1_SHIFT | 0xFFu << MICROCODE_SRC2_SHIFT)) |
		constant << MICROCODE_SRC1_SHIFT | constant << MICROCODE_SRC2_SHIFT;
	return NT_SUCCESS(xsdk_shader_load(shader, container, sizeof microcode_pixel_shader));
}

static void set_color(uint32_t constant, uint32_t argb)
{
	const float color[4] = { (argb >> 16 & 0xFF) / 255.0f, (argb >> 8 & 0xFF) / 255.0f, (argb & 0xFF) / 255.0f, 1.0f };
	xsdk_gpu_set_pixel_constants(constant, color, 1);
}

// Where position 0 lands. Edges half a pixel early, as the other tests place theirs
// (xenia:src/xenia/gpu/draw_util.cc:837).
static void place(uint32_t cell)
{
	const float vertex[VERTEX_CONSTANTS][4] = {
		{ 1.0f, -2.0f, 1.0f, 1.0f },
		{ (float)cell - 1.0f - 1.0f / WIDTH, 1.0f + 1.0f / HEIGHT, 0.0f, 0.0f },
	};
	xsdk_gpu_set_vertex_constants(0, &vertex[0][0], VERTEX_CONSTANTS);
}

static void draw(const XsdkShader *pixel)
{
	xsdk_gpu_set_shaders(&vertex_shader, pixel);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, QUAD_VERTICES);
}

static bool draw_layout_changed(void)
{
	draw(&pixel_shader);
	if (!wait_idle() || !set_position(1))
		return false;
	set_color(0, SECOND_ARGB);
	draw(&pixel_shader);
	return true;
}

static bool draw_replaced(void)
{
	draw(&pixel_shader);
	if (!wait_idle())
		return false;
	const uint32_t address = pixel_shader.address;
	const uint32_t dword_count = pixel_shader.dword_count;
	xsdk_shader_free(&pixel_shader);
	if (!load_pixel_shader(&pixel_shader, 1))
		return false;
	rounds_reused += pixel_shader.address == address && pixel_shader.dword_count == dword_count;
	place(1);
	draw(&pixel_shader);
	// The next round starts with the shader reading constant 0 again.
	if (!wait_idle())
		return false;
	xsdk_shader_free(&pixel_shader);
	return load_pixel_shader(&pixel_shader, 0);
}

static bool draw_recorded(void)
{
	xsdk_gpu_execute(&recording);
	if (!wait_idle() || !set_position(1))
		return false;
	set_color(0, SECOND_ARGB);
	xsdk_gpu_execute(&recording);
	return true;
}

// The GPU never runs the unrelated shader, so it may be freed with draws queued.
static bool draw_unrelated_freed(void)
{
	XsdkShader unrelated;
	for (uint32_t i = 0; i < 2 * UNRELATED_PAIRS; i++) {
		if (!load_pixel_shader(&unrelated, 1))
			return false;
		xsdk_shader_free(&unrelated);
		set_color(0, i % 2 ? SECOND_ARGB : FIRST_ARGB);
		place(i % 2);
		draw(&pixel_shader);
	}
	return true;
}

// A resolve stores the colour's bytes B, G, R, A (docs/HARDWARE.md).
static bool holds(uint32_t stored, uint32_t argb)
{
	const uint32_t want = __builtin_bswap32(argb);
	for (uint32_t shift = 8; shift <= 24; shift += 8) {
		const uint32_t got = stored >> shift & 0xFF;
		const uint32_t wanted = want >> shift & 0xFF;
		if ((got > wanted ? got - wanted : wanted - got) > CHANNEL_TOLERANCE)
			return false;
	}
	return true;
}

static bool run_case(const Case *run, uint32_t vertices, volatile const uint32_t *pixels)
{
	uint32_t new_code = 0;
	uint32_t old_code = 0;
	for (uint32_t round = 0; round < ROUNDS; round++) {
		xsdk_gpu_set_target(WIDTH, HEIGHT);
		xsdk_gpu_set_vertices(0, vertices, sizeof square);
		set_color(0, FIRST_ARGB);
		set_color(1, SECOND_ARGB);
		place(0);
		const bool drawn = set_position(0) && run->draw();
		xsdk_gpu_resolve(xsdk_gpu_address(pixels), WIDTH, HEIGHT, CLEAR_ARGB);
		if (!wait_idle() || !drawn) {
			xsdk_log_write("stale shaders: %s: round %u couldn't be drawn", run->name, (unsigned)round);
			return false;
		}
		const uint32_t left = pixels[tiled_index(CELL / 2, CELL / 2, WIDTH)];
		const uint32_t right = pixels[tiled_index(CELL + CELL / 2, CELL / 2, WIDTH)];
		if (holds(left, FIRST_ARGB) && holds(right, SECOND_ARGB))
			new_code++;
		else if (holds(left, run->old_left) && holds(right, run->old_right))
			old_code++;
		else
			xsdk_log_write("stale shaders: %s: round %u drew neither code's cells: %08X and %08X", run->name,
				(unsigned)round, (unsigned)left, (unsigned)right);
	}
	xsdk_log_write("stale shaders: %s: of %u rounds, %u with the new code, %u with the old code, %u neither", run->name,
		(unsigned)ROUNDS, (unsigned)new_code, (unsigned)old_code, (unsigned)(ROUNDS - new_code - old_code));
	return new_code == ROUNDS;
}

static volatile uint32_t *upload_square(void)
{
	volatile uint32_t *const vertices = xsdk_gpu_alloc(sizeof square);
	if (!vertices)
		return NULL;
	uint32_t words[sizeof square / 4];
	memcpy(words, square, sizeof square);
	for (uint32_t i = 0; i < sizeof square / 4; i++)
		vertices[i] = words[i];
	__asm__ volatile("sync" ::: "memory");
	xsdk_gpu_invalidate(xsdk_gpu_address(vertices), sizeof square);
	return vertices;
}

static void run_cases(uint32_t vertices, volatile const uint32_t *pixels)
{
	// eDRAM starts as whatever the last test left; this clears it.
	xsdk_gpu_set_target(WIDTH, HEIGHT);
	xsdk_gpu_resolve(xsdk_gpu_address(pixels), WIDTH, HEIGHT, CLEAR_ARGB);
	check("stale shaders: a vertex shader given another layout draws with it",
		run_case(&(const Case){ "layout changed", draw_layout_changed, SECOND_ARGB, CLEAR_ARGB }, vertices, pixels));
	check("stale shaders: a pixel shader freed and replaced draws the new one",
		run_case(&(const Case){ "replaced", draw_replaced, FIRST_ARGB, FIRST_ARGB }, vertices, pixels));
	// Elsewhere, or of another size, the case above shows nothing.
	check("stale shaders: the replacement took the freed one's address and size", rounds_reused == ROUNDS);
	xsdk_gpu_record_begin(&recording);
	draw(&pixel_shader);
	const bool recorded = NT_SUCCESS(xsdk_gpu_record_end());
	check("stale shaders: a recording draws with its vertex shader's new layout",
		recorded && run_case(&(const Case){ "recorded", draw_recorded, SECOND_ARGB, CLEAR_ARGB }, vertices, pixels));
	// Its draws' own code never changes, so there's no old code to tell apart.
	check("stale shaders: an unrelated shader freed between queued draws changes neither",
		run_case(&(const Case){ "unrelated freed", draw_unrelated_freed, FIRST_ARGB, SECOND_ARGB }, vertices, pixels));
}

void test_stale_shaders(void)
{
	const NTSTATUS status = xsdk_gpu_open();
	check("stale shaders: GPU open", NT_SUCCESS(status));
	if (!NT_SUCCESS(status))
		return;
	volatile uint32_t *const vertices = upload_square();
	volatile uint32_t *const pixels = xsdk_gpu_alloc(xsdk_gpu_resolve_bytes(WIDTH, HEIGHT));
	const bool made = vertices && pixels && NT_SUCCESS(xsdk_gpu_command_buffer_create(&recording, COMMAND_DWORDS)) &&
		NT_SUCCESS(xsdk_shader_load(&vertex_shader, constant_vertex_shader, sizeof constant_vertex_shader)) &&
		load_pixel_shader(&pixel_shader, 0);
	check("stale shaders: buffers and shaders", made);
	if (made)
		run_cases(xsdk_gpu_address(vertices), pixels);
	(void)wait_idle();
	xsdk_shader_free(&pixel_shader);
	xsdk_shader_free(&vertex_shader);
	xsdk_gpu_command_buffer_free(&recording);
	xsdk_gpu_free(pixels);
	xsdk_gpu_free(vertices);
	check("stale shaders: GPU close", NT_SUCCESS(xsdk_gpu_close()));
}
