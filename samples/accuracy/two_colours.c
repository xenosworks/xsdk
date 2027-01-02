// Blending by two colours, which OpenGL and Vulkan have: a pixel shader gives a second colour that isn't drawn but says
// how much of what's behind comes through. This draws glass over moving stripes: as two colours would have it, and by
// each of the 32 codes RB_BLENDCONTROL has room for in a factor (xenia:src/xenia/gpu/registers.h:780-794), to see
// whether any reads the second colour. Xenia names 15 of them, none of them that (xenos.h:708-723).

#include "demo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"
#include "xsdk/text.h"

#include DEMO_SHADERS

enum {
	WIDTH = 1280,
	HEIGHT = 720,
	CODES = 32,
	COLUMNS = 8,
	TILE_WIDTH = 150,
	TILE_HEIGHT = 92,
	TILE_PITCH_X = 158,
	TILE_PITCH_Y = 101,
	TILES_X = 12,
	TILES_Y = 312,
	// The stripes show bare above the glass, where a tile's name is.
	TILE_BARE = 32,
	TILE_BARE_ROW = 27,
	TILE_GLASS_ROW = 62,
	PANEL_WIDTH = 400,
	PANEL_HEIGHT = 150,
	PANEL_X = 12,
	PANEL_Y = 104,
	PANEL_BARE = 50,
	NOTE_X = 440,
	TITLE_Y = 44,
	CAPTION_Y = 80,
	ANSWER_Y = 264,
	// Each tile's stripes and glass, then the panel's.
	BOXES = CODES + 1,
	QUADS = 2 * BOXES,
	VERTICES_BYTES = QUADS * QUAD_CORNERS * CORNER_BYTES,
	// The codes without a name come in one at a time, this many frames apart, done well before the last check.
	FIRST_UNNAMED_FRAME = 40,
	UNNAMED_FRAMES = 5,
	SAMPLES = 6,
	TOLERANCE = 5,
	TEXT_BYTES = 128,
	WHITE = 0xFFFFFFFF,
	YELLOW = 0xFFFFE060,
	GREEN = 0xFF60FF80,
	// eDRAM's tiles for 1280x720, 80 by 16 pixels each: the picture where xsdk_gpu_set_target has it, and the second
	// colour's target on the depth's, which nothing here reads.
	TARGET_TILES = WIDTH / 80 * (HEIGHT / 16),
	UNKNOWN = -1,
};

// What the glass adds, and what it lets through; the alphas and the constant colour tell one factor from another.
static const float first[4] = { 0.10f, 0.05f, 0.20f, 0.6f };
static const float second[4] = { 0.90f, 0.30f, 0.10f, 0.9f };
static const float constant[4] = { 0.55f, 0.75f, 0.30f, 0.8f };
// The stripes' (shaders/stripes.frag).
static const float behind_alpha = 0.7f;

// What a factor may be: a colour or its alpha, or 1 less it. The names of Xenia's 15 come first, each at its code.
typedef enum {
	FROM_NOTHING,
	FROM_FIRST,
	FROM_BEHIND,
	FROM_CONSTANT,
	FROM_SECOND,
	FROM_SATURATE,
} Source;

typedef struct {
	const char *name;
	int32_t code;
	Source source;
	bool alpha;
	bool less;
} Factor;

static const Factor factors[] = {
	{ "zero", XSDK_BLEND_ZERO, FROM_NOTHING, false, false },
	{ "one", XSDK_BLEND_ONE, FROM_NOTHING, false, true },
	{ "first", XSDK_BLEND_SRC_COLOR, FROM_FIRST, false, false },
	{ "1-first", XSDK_BLEND_ONE_MINUS_SRC_COLOR, FROM_FIRST, false, true },
	{ "first a", XSDK_BLEND_SRC_ALPHA, FROM_FIRST, true, false },
	{ "1-first a", XSDK_BLEND_ONE_MINUS_SRC_ALPHA, FROM_FIRST, true, true },
	{ "behind", XSDK_BLEND_DST_COLOR, FROM_BEHIND, false, false },
	{ "1-behind", XSDK_BLEND_ONE_MINUS_DST_COLOR, FROM_BEHIND, false, true },
	{ "behind a", XSDK_BLEND_DST_ALPHA, FROM_BEHIND, true, false },
	{ "1-behind a", XSDK_BLEND_ONE_MINUS_DST_ALPHA, FROM_BEHIND, true, true },
	{ "constant", XSDK_BLEND_CONSTANT_COLOR, FROM_CONSTANT, false, false },
	{ "1-constant", XSDK_BLEND_ONE_MINUS_CONSTANT_COLOR, FROM_CONSTANT, false, true },
	{ "const a", XSDK_BLEND_CONSTANT_ALPHA, FROM_CONSTANT, true, false },
	{ "1-const a", XSDK_BLEND_ONE_MINUS_CONSTANT_ALPHA, FROM_CONSTANT, true, true },
	{ "saturate", XSDK_BLEND_SRC_ALPHA_SATURATE, FROM_SATURATE, true, false },
	{ "SECOND", UNKNOWN, FROM_SECOND, false, false },
	{ "1-SECOND", UNKNOWN, FROM_SECOND, false, true },
	{ "SECOND a", UNKNOWN, FROM_SECOND, true, false },
	{ "1-SECOND a", UNKNOWN, FROM_SECOND, true, true },
};

enum {
	FACTORS = sizeof factors / sizeof factors[0],
};

static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
};

static const XsdkBlend plain = {
	.color_source = XSDK_BLEND_ONE, .alpha_source = XSDK_BLEND_ONE, .write_mask = XSDK_WRITE_ALL
};

static XsdkShader place;
static XsdkShader stripes;
static XsdkShader glass;
static volatile uint32_t *vertices;
static bool shown[CODES];
// Whether any code without a name has been drawn yet.
static bool tried;
static char names[CODES][TEXT_BYTES];
static char answer[TEXT_BYTES] = "Looking...";

static int32_t named_factor(uint32_t code)
{
	for (uint32_t i = 0; i < FACTORS; i++) {
		if (factors[i].code == (int32_t)code)
			return (int32_t)i;
	}
	return UNKNOWN;
}

static uint32_t tile_x(uint32_t code)
{
	return TILES_X + code % COLUMNS * TILE_PITCH_X;
}

static uint32_t tile_y(uint32_t code)
{
	return TILES_Y + code / COLUMNS * TILE_PITCH_Y;
}

static NTSTATUS load(XsdkShader *shader, const XsdkBuiltShader *built)
{
	return xsdk_shader_load(shader, built->container, built->container_bytes);
}

static NTSTATUS load_shaders(void)
{
	NTSTATUS status = load(&place, &place_vert);
	if (NT_SUCCESS(status))
		status = load(&stripes, &stripes_frag);
	if (NT_SUCCESS(status))
		status = load(&glass, &glass_frag);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(&place, layout, 2, (const uint32_t[]){ CORNER_BYTES });
	return status;
}

// A box of pixels, its stripes the same in every box: x 0 to 1 across it. A pixel's centre is on a whole number
// (docs/HARDWARE.md), so the edges are half a pixel up and left.
static void put_box(float (*corners)[CORNER_FLOATS], uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
	const float left = ((float)x - 0.5f) / (WIDTH / 2) - 1.0f;
	const float top = 1.0f - ((float)y - 0.5f) / (HEIGHT / 2);
	const float bounds[4] = { left, top - (float)height / (HEIGHT / 2), left + (float)width / (WIDTH / 2), top };
	demo_quad(corners, bounds, (const float[]){ 0, 0, 0, 0 }, (const float[]){ 1, 1, 1, 1 });
}

bool demo_make(void)
{
	NTSTATUS status = load_shaders();
	if (NT_SUCCESS(status))
		status = xsdk_text_open();
	vertices = xsdk_gpu_alloc(VERTICES_BYTES);
	if (!NT_SUCCESS(status) || !vertices) {
		xsdk_log_write("%s: making the shaders and vertices failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return false;
	}
	// Each box's stripes, then its glass.
	static float corners[QUADS][QUAD_CORNERS][CORNER_FLOATS];
	for (uint32_t i = 0; i < CODES; i++) {
		const int32_t factor = named_factor(i);
		shown[i] = factor != UNKNOWN;
		(void)snprintf(names[i], sizeof names[i], "%u %s", (unsigned)i, shown[i] ? factors[factor].name : "?");
		put_box(corners[2 * i], tile_x(i), tile_y(i), TILE_WIDTH, TILE_HEIGHT);
		put_box(corners[2 * i + 1], tile_x(i), tile_y(i) + TILE_BARE, TILE_WIDTH, TILE_HEIGHT - TILE_BARE);
	}
	put_box(corners[2 * CODES], PANEL_X, PANEL_Y, PANEL_WIDTH, PANEL_HEIGHT);
	put_box(corners[2 * CODES + 1], PANEL_X, PANEL_Y + PANEL_BARE, PANEL_WIDTH, PANEL_HEIGHT - PANEL_BARE);
	demo_write(vertices, corners, sizeof corners);
	return true;
}

// A shader's one colour drawn as it is, its alpha too.
static void set_plain(void)
{
	XsdkBlendState state;
	xsdk_gpu_blend_state(&state, &plain);
	xsdk_gpu_set_blend(&state);
}

// The first colour, plus what's behind times the factor with this code. The second goes to a target of its own, which
// nothing reads, as the GPU has no other place for it.
static void set_factor(uint32_t code)
{
	const XsdkBlend setting = { .color_source = XSDK_BLEND_ONE,
		.color_dest = code,
		.alpha_source = XSDK_BLEND_ZERO,
		.alpha_dest = XSDK_BLEND_ONE,
		.write_mask = XSDK_WRITE_ALL };
	XsdkBlendState states[2];
	xsdk_gpu_blend_state(&states[0], &setting);
	xsdk_gpu_blend_state(&states[1], &plain);
	xsdk_gpu_set_blends(states, 2);
}

static void draw_quad(uint32_t quad)
{
	xsdk_gpu_set_vertices(
		0, xsdk_gpu_address(vertices) + quad * QUAD_CORNERS * CORNER_BYTES, QUAD_CORNERS * CORNER_BYTES);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, QUAD_CORNERS);
}

static void draw_stripes(float seconds)
{
	xsdk_gpu_set_shaders(&place, &stripes);
	xsdk_built_shader_set_literals(&place_vert);
	xsdk_built_shader_set_literals(&stripes_frag);
	xsdk_gpu_set_pixel_constants(STRIPES_FRAG_PUSH, (const float[]){ seconds, 0, 0, 0 }, 1);
	set_plain();
	for (uint32_t i = 0; i < BOXES; i++)
		draw_quad(2 * i);
}

static void draw_glass(const XsdkShader *pixel, uint32_t push, uint32_t box)
{
	const float colors[2][4] = { { first[0], first[1], first[2], first[3] },
		{ second[0], second[1], second[2], second[3] } };
	xsdk_gpu_set_shaders(&place, pixel);
	xsdk_gpu_set_pixel_constants(push, &colors[0][0], 2);
	draw_quad(2 * box + 1);
}

// The next code without a name, where this frame brings one in, or UNKNOWN. It's logged before the GPU sees it, so if
// that stops the console, the log's last line says which it was.
static int32_t next_code(uint32_t frame)
{
	if (frame < FIRST_UNNAMED_FRAME || frame % UNNAMED_FRAMES)
		return UNKNOWN;
	for (uint32_t i = 0; i < CODES; i++) {
		if (shown[i])
			continue;
		xsdk_log_write("%s: trying code %u, which has no name", DEMO_NAME, (unsigned)i);
		(void)snprintf(answer, sizeof answer, "Trying the codes without a name: %u", (unsigned)i);
		shown[i] = true;
		tried = true;
		return (int32_t)i;
	}
	return UNKNOWN;
}

static void draw_words(void)
{
	xsdk_text_draw(TILES_X, TITLE_Y, 1, WHITE,
		"Blending by two colours: does any of the GPU's 32 blend codes let the stripes through by the second one?");
	xsdk_text_draw(PANEL_X, CAPTION_Y, 1, WHITE, "WANTED (made with a constant colour)");
	xsdk_text_draw(NOTE_X, CAPTION_Y, 1, WHITE, "A shader that gives a second colour doesn't compile:");
	xsdk_text_draw(NOTE_X, PANEL_Y + PANEL_BARE, 1, YELLOW,
		"o_second: layout(index = 1) is a second colour to blend by,\nwhich the GPU's blender can't read");
	xsdk_text_draw(TILES_X, ANSWER_Y, 1, GREEN, answer);
	for (uint32_t i = 0; i < CODES; i++)
		xsdk_text_draw((int32_t)tile_x(i) + 4, (int32_t)tile_y(i) + 2, 1, 0xFF000000, names[i]);
}

void demo_draw(float seconds, uint32_t frame)
{
	const int32_t trying = next_code(frame);
	const XsdkColorTarget targets[] = { { .format = XSDK_TARGET_8_8_8_8, .tile = TARGET_TILES },
		{ .format = XSDK_TARGET_8_8_8_8, .tile = 0 } };
	xsdk_gpu_set_targets(WIDTH, HEIGHT, targets, 2, 0);
	draw_stripes(seconds);
	xsdk_gpu_set_blend_constants(second);
	set_factor(XSDK_BLEND_CONSTANT_COLOR);
	draw_glass(&glass, GLASS_FRAG_PUSH, CODES);
	xsdk_gpu_set_blend_constants(constant);
	for (uint32_t i = 0; i < CODES; i++) {
		if (!shown[i])
			continue;
		set_factor(i);
		draw_glass(&glass, GLASS_FRAG_PUSH, i);
	}
	draw_words();
	if (trying != UNKNOWN && !demo_wait())
		xsdk_log_write("%s: code %d stopped the GPU", DEMO_NAME, (int)trying);
}

// The share of what's behind a factor lets through, in red, green or blue.
static float share(const Factor *factor, const float *behind, uint32_t channel)
{
	const float all_behind[4] = { behind[0], behind[1], behind[2], behind_alpha };
	const float *const colors[] = {
		[FROM_FIRST] = first, [FROM_BEHIND] = all_behind, [FROM_CONSTANT] = constant, [FROM_SECOND] = second
	};
	float value = 0.0f;
	if (factor->source == FROM_SATURATE)
		value = fminf(first[3], 1.0f - behind_alpha);
	else if (factor->source != FROM_NOTHING)
		value = colors[factor->source][factor->alpha ? 3 : channel];
	return factor->less ? 1.0f - value : value;
}

// A pixel's red, green or blue, from a row of bytes B, G, R, A (samples/accuracy/demo.h, demo_row).
static uint32_t channel_of(uint32_t pixel, uint32_t channel)
{
	return pixel >> 8 * (channel + 1) & 0xFF;
}

static bool matches(const Factor *factor, const uint32_t *bare, const uint32_t *through)
{
	for (uint32_t i = 0; i < SAMPLES; i++) {
		float behind[3];
		for (uint32_t c = 0; c < 3; c++)
			behind[c] = (float)channel_of(bare[i], c) / 255.0f;
		for (uint32_t c = 0; c < 3; c++) {
			const float want = fminf(first[c] + behind[c] * share(factor, behind, c), 1.0f) * 255.0f;
			if (fabsf((float)channel_of(through[i], c) - want) > TOLERANCE)
				return false;
		}
	}
	return true;
}

// The factor a tile's pixels show, its own name's before the others; UNKNOWN for none of them.
static int32_t factor_shown(uint32_t code, const uint32_t *bare, const uint32_t *through)
{
	const int32_t own = named_factor(code);
	if (own != UNKNOWN && matches(&factors[own], bare, through))
		return own;
	for (uint32_t i = 0; i < FACTORS; i++) {
		if (matches(&factors[i], bare, through))
			return (int32_t)i;
	}
	return UNKNOWN;
}

// The mean share of what's behind that came through, in thousandths.
static void log_shares(uint32_t code, const uint32_t *bare, const uint32_t *through)
{
	int32_t shares[3];
	for (uint32_t c = 0; c < 3; c++) {
		float came = 0.0f;
		float behind = 0.0f;
		for (uint32_t i = 0; i < SAMPLES; i++) {
			came += (float)channel_of(through[i], c) - 255.0f * first[c];
			behind += (float)channel_of(bare[i], c);
		}
		shares[c] = (int32_t)lroundf(1000.0f * came / behind);
	}
	xsdk_log_write("%s: code %s: lets through %d, %d and %d thousandths of red, green and blue", DEMO_NAME, names[code],
		(int)shares[0], (int)shares[1], (int)shares[2]);
}

void demo_check(uint32_t address, uint32_t width, uint32_t height, uint32_t frame)
{
	static uint32_t bare_row[DEMO_MAX_WIDTH];
	static uint32_t glass_row[DEMO_MAX_WIDTH];
	if (!tried || width != WIDTH || height != HEIGHT)
		return;
	uint32_t seconds_found = 0;
	uint32_t wrong = 0;
	uint32_t drawn = 0;
	char found[TEXT_BYTES / 2] = "";
	for (uint32_t i = 0; i < CODES; i++) {
		uint32_t bare[SAMPLES];
		uint32_t through[SAMPLES];
		if (!shown[i])
			continue;
		if (!demo_row(address, width, height, tile_y(i) + TILE_BARE_ROW, bare_row) ||
			!demo_row(address, width, height, tile_y(i) + TILE_GLASS_ROW, glass_row))
			return;
		for (uint32_t s = 0; s < SAMPLES; s++) {
			const uint32_t x = tile_x(i) + (2 * s + 1) * TILE_WIDTH / (2 * SAMPLES);
			bare[s] = bare_row[x];
			through[s] = glass_row[x];
		}
		const int32_t factor = factor_shown(i, bare, through);
		(void)snprintf(
			names[i], sizeof names[i], "%u %s", (unsigned)i, factor == UNKNOWN ? "no match" : factors[factor].name);
		log_shares(i, bare, through);
		drawn++;
		wrong += named_factor(i) != UNKNOWN && factor != named_factor(i);
		if (factor != UNKNOWN && factors[factor].source == FROM_SECOND) {
			const size_t length = strlen(found);
			(void)snprintf(found + length, sizeof found - length, "%s%u", seconds_found ? ", " : "", (unsigned)i);
			seconds_found++;
		}
	}
	(void)snprintf(answer, sizeof answer, "%u of %u codes drawn. Codes that read the second colour: %s.%s",
		(unsigned)drawn, (unsigned)CODES, seconds_found ? found : "none",
		wrong ? " But a named code didn't do as named." : "");
	xsdk_log_write("%s: frame %u: %s", DEMO_NAME, (unsigned)frame, answer);
}

void demo_end(void)
{
	xsdk_text_close();
}
