#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "probe_gpu.h"
#include "tiled_index.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

// Whether a flip tears at a 4:3 output, by how it is written: each variant scales a 1280x720 surface into the window's
// three quarters of the lines, as src/display.c does, then moves a vertical bar 8 pixels a frame across two buffers,
// drawn by the CPU into the one off screen, which a vblank callback of the probe's own flips to as xsdk_present does;
// the bar's colour names the variant for the person watching (docs/HARDWARE.md, "Letterboxing in the output's
// window"). The callback records the line counter, the CRTC's position (D1CRTC_STATUS_POSITION) and how long the
// display took the flip. The display opens in the kernel's mode, so xsdk itself writes nothing to the scaler; the
// kernel's values go back at the end.

enum {
	WIDE = 1280,
	SURFACE_ROWS = 992,
	HOLD_MS = 8000,
	STEP = 8,
	FRAME_TIMEOUT_MS = 100,
	SETTLE_MS = 200,
	DOUBLE_BUFFER_POLLS = 100000,
	SCALE_ONE_LOG2 = 24,
	BUILT_IN = 0x100,
	TWO_TAPS = 0x101,
	GREY = 0xFF404040,
	WHITE = 0xFFFFFFFF,
	RED = 0xFFFF0000,
	GREEN = 0xFF00FF00,
	BLUE = 0xFF4080FF,
	BAR = 64,
};

enum {
	D1CRTC_V_TOTAL = 0x1804,
	D1CRTC_V_BLANK_START_END = 0x1805,
	D1CRTC_STATUS_POSITION = 0x1828,
	UNKNOWN_1951 = 0x1951,
	R500_D1MODE_V_COUNTER = 0x194C,
	AVIVO_D1MODE_VIEWPORT_START = 0x1960,
	AVIVO_D1SCL_SCALER_TAP_CONTROL = 0x1965,
	UNKNOWN_196C = 0x196C,
	UNKNOWN_196D = 0x196D,
	UNKNOWN_196E = 0x196E,
	UNKNOWN_1970 = 0x1970,
	UNKNOWN_1971 = 0x1971,
	UNKNOWN_1972 = 0x1972,
	AVIVO_D1SCL_UPDATE = 0x1973,
	UNKNOWN_197A = 0x197A,
	UNKNOWN_1811 = 0x1811,
	UNKNOWN_1812 = 0x1812,
	UNKNOWN_1813 = 0x1813,
	UNKNOWN_1814 = 0x1814,
};

enum {
	SCALER_ENABLE,
	SCALER_TAP_CONTROL,
	VIEWPORT_SIZE,
	VIEWPORT_WIDTH_QUARTER,
	HORIZONTAL_FILTER,
	HORIZONTAL_SCALE,
	HORIZONTAL_PHASE,
	VERTICAL_FILTER,
	VERTICAL_SCALE,
	VERTICAL_PHASE,
	VIEWPORT_START,
	WINDOW_TOP,
	WINDOW_BOTTOM,
	WINDOW_LEFT,
	WINDOW_RIGHT,
	WRITTEN,
};

static const uint32_t written[WRITTEN] = { AVIVO_D1SCL_SCALER_ENABLE, AVIVO_D1SCL_SCALER_TAP_CONTROL,
	AVIVO_D1MODE_VIEWPORT_SIZE, UNKNOWN_197A, UNKNOWN_196C, UNKNOWN_196D, UNKNOWN_196E, UNKNOWN_1970, UNKNOWN_1971,
	UNKNOWN_1972, AVIVO_D1MODE_VIEWPORT_START, UNKNOWN_1811, UNKNOWN_1812, UNKNOWN_1813, UNKNOWN_1814 };

// How a flip is written: forced, the address then D1CRTC_DOUBLE_BUFFER_CONTROL, which the display takes at once, as
// xsdk_display_flip does; or the address alone, as D3D's vertical blank interrupt and swap callback write it (XAM,
// D3D::VerticalBlankInterrupt and D3D::SwapCallback), for the display to take as it will.
typedef enum { FORCED, ADDRESS_ONLY } FlipWrite;

typedef struct {
	const char *name;
	uint32_t height;
	// The viewport's first row in the surface, and whether the picture takes the output's middle three quarters.
	uint32_t top;
	bool boxed;
	uint32_t colour;
	FlipWrite write;
	// Whether the flip is written at the line interrupt before vblank, not at vblank.
	bool at_line;
} Variant;

static const Variant variants[] = {
	{ "white: window, forced at vblank (xsdk now)", 720, 0, true, WHITE, FORCED, false },
	{ "red: window, the address alone at vblank (D3D)", 720, 0, true, RED, ADDRESS_ONLY, false },
	{ "green: window, the address alone at the line before vblank", 720, 0, true, GREEN, ADDRESS_ONLY, true },
	{ "blue: window, forced at vblank again", 720, 0, true, BLUE, FORCED, false },
};

static volatile uint32_t *const r = probe_gpu_registers;

typedef struct {
	volatile uint32_t addresses[2];
	// Frames drawn, and frames shown: the callback shows the newest drawn one, buffer frame % 2.
	volatile uint32_t drawn;
	volatile uint32_t shown;
	volatile uint32_t flips;
	volatile uint32_t enter_low;
	volatile uint32_t enter_high;
	volatile uint32_t taken_low;
	volatile uint32_t taken_high;
	volatile uint32_t counter_low;
	volatile uint32_t counter_high;
	volatile uint32_t polls_high;
	volatile uint32_t active_takes;
	volatile uint32_t active_line;
	volatile bool on;
	FlipWrite write;
	bool at_line;
} Flips;

static Flips flips;
// The CRTC's active lines, from D1CRTC_V_BLANK_START_END: blank starts at the low half's line and ends at the high's.
static uint32_t active_first;
static uint32_t active_end;

static void put(volatile uint32_t *pixels, uint32_t x, uint32_t y, uint32_t argb)
{
	pixels[tiled_index(x, y, WIDE)] = __builtin_bswap32(argb);
}

static void fill(volatile uint32_t *pixels)
{
	for (uint32_t y = 0; y < SURFACE_ROWS; y++)
		for (uint32_t x = 0; x < WIDE; x++)
			put(pixels, x, y, GREY);
	__asm__ volatile("sync" ::: "memory");
}

// Moves the bar in a buffer from where it was two frames ago to x.
static void move_bar(volatile uint32_t *pixels, uint32_t old_x, uint32_t x, uint32_t colour)
{
	for (uint32_t y = 0; y < SURFACE_ROWS; y++) {
		for (uint32_t i = 0; i < BAR; i++) {
			put(pixels, old_x + i, y, GREY);
		}
		for (uint32_t i = 0; i < BAR; i++)
			put(pixels, x + i, y, colour);
	}
	__asm__ volatile("sync" ::: "memory");
}

static uint32_t bar_x(uint32_t frame)
{
	const uint32_t span = (WIDE - BAR) / STEP;
	const uint32_t step = frame % (2 * span);
	return (step < span ? step : 2 * span - step) * STEP;
}

static uint32_t vertical(uint32_t position)
{
	return position & 0x1FFF;
}

static uint32_t low(uint32_t a, uint32_t b)
{
	return a < b ? a : b;
}

static uint32_t high(uint32_t a, uint32_t b)
{
	return a > b ? a : b;
}

static void on_interrupt(uint32_t source, void *context)
{
	(void)source;
	(void)context;
	if (!flips.on || (bool)(r[UNKNOWN_1951] & 1) == flips.at_line || flips.drawn == flips.shown)
		return;
	const uint32_t enter = vertical(r[D1CRTC_STATUS_POSITION]);
	const uint32_t counter = r[R500_D1MODE_V_COUNTER];
	const uint32_t frame = flips.drawn;
	const uint32_t address = flips.addresses[frame & 1];
	r[UNKNOWN_0A10] = address;
	r[D1GRPH_PRIMARY_SURFACE_ADDRESS] = address;
	uint32_t polls = 0;
	if (flips.write == FORCED) {
		r[D1CRTC_DOUBLE_BUFFER_CONTROL] = 1;
		while (r[D1CRTC_DOUBLE_BUFFER_CONTROL] && polls < DOUBLE_BUFFER_POLLS)
			polls++;
		r[D1CRTC_DOUBLE_BUFFER_CONTROL] = 0;
	}
	const uint32_t taken = vertical(r[D1CRTC_STATUS_POSITION]);
	flips.enter_low = low(enter, flips.enter_low);
	flips.enter_high = high(enter, flips.enter_high);
	flips.taken_low = low(taken, flips.taken_low);
	flips.taken_high = high(taken, flips.taken_high);
	flips.counter_low = low(counter, flips.counter_low);
	flips.counter_high = high(counter, flips.counter_high);
	flips.polls_high = high(polls, flips.polls_high);
	if (taken >= active_first && taken < active_end) {
		if (!flips.active_takes)
			flips.active_line = taken;
		flips.active_takes = flips.active_takes + 1;
	}
	flips.flips = flips.flips + 1;
	flips.shown = frame;
}

static uint32_t scale(uint32_t source, uint32_t output)
{
	return (uint32_t)(((uint64_t)source << SCALE_ONE_LOG2) / output);
}

static void write_scaler(const uint32_t *values)
{
	r[AVIVO_D1SCL_UPDATE] = 0x10000;
	for (uint32_t i = 0; i < WRITTEN; i++)
		r[written[i]] = values[i];
	r[AVIVO_D1SCL_UPDATE] = 0;
}

static uint32_t elapsed_ms(const struct timespec *start)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000);
}

static void run(const Variant *variant, const uint32_t *start, const VIDEO_MODE *mode, volatile uint32_t *const *buffers)
{
	const uint32_t lines = variant->boxed ? mode->display_height * 3 / 4 & ~1u : mode->display_height;
	uint32_t values[WRITTEN];
	values[SCALER_ENABLE] = 1;
	values[SCALER_TAP_CONTROL] = TWO_TAPS;
	values[VIEWPORT_SIZE] = WIDE << 16 | variant->height;
	values[VIEWPORT_WIDTH_QUARTER] = WIDE / 4 - 1;
	values[HORIZONTAL_FILTER] = start[HORIZONTAL_FILTER] | BUILT_IN;
	values[VERTICAL_FILTER] = start[VERTICAL_FILTER] | BUILT_IN;
	values[HORIZONTAL_SCALE] = scale(WIDE, mode->display_width);
	values[VERTICAL_SCALE] = scale(variant->height, lines);
	values[HORIZONTAL_PHASE] = (3u << 15) + (values[HORIZONTAL_SCALE] >> 9);
	values[VERTICAL_PHASE] = (3u << 15) + (values[VERTICAL_SCALE] >> 9);
	values[VIEWPORT_START] = variant->top;
	values[WINDOW_TOP] = (mode->display_height - lines) / 2;
	values[WINDOW_BOTTOM] = mode->display_height - lines - values[WINDOW_TOP];
	values[WINDOW_LEFT] = 0;
	values[WINDOW_RIGHT] = 0;
	flips.on = false;
	write_scaler(values);
	r[D1GRPH_PITCH] = WIDE;
	r[D1GRPH_X_END] = WIDE;
	r[D1GRPH_Y_END] = variant->top + variant->height;
	flips.write = variant->write;
	flips.at_line = variant->at_line;
	flips.addresses[0] = xsdk_gpu_address(buffers[0]);
	flips.addresses[1] = xsdk_gpu_address(buffers[1]);
	fill(buffers[0]);
	fill(buffers[1]);
	flips.drawn = flips.shown = 0;
	r[UNKNOWN_0A10] = flips.addresses[0];
	r[D1GRPH_PRIMARY_SURFACE_ADDRESS] = flips.addresses[0];
	(void)xsdk_thread_sleep(SETTLE_MS);
	flips.flips = 0;
	flips.enter_low = flips.taken_low = flips.counter_low = 0xFFFFFFFF;
	flips.enter_high = flips.taken_high = flips.counter_high = flips.polls_high = 0;
	flips.active_takes = 0;
	flips.active_line = 0;
	__asm__ volatile("sync" ::: "memory");
	flips.on = true;
	struct timespec begun;
	(void)clock_gettime(CLOCK_MONOTONIC, &begun);
	uint32_t waits = 0;
	for (uint32_t frame = 1; elapsed_ms(&begun) < HOLD_MS; frame++) {
		// Buffer frame % 2 last held frame - 2, and is off screen once frame - 1 shows.
		struct timespec wait;
		(void)clock_gettime(CLOCK_MONOTONIC, &wait);
		while (flips.shown != frame - 1 && elapsed_ms(&wait) < FRAME_TIMEOUT_MS)
			;
		waits += flips.shown != frame - 1;
		move_bar(buffers[frame & 1], frame >= 2 ? bar_x(frame - 2) : 0, bar_x(frame), variant->colour);
		__asm__ volatile("lwsync" ::: "memory");
		flips.drawn = frame;
	}
	flips.on = false;
	xsdk_log_write("flip480: %s: %u frames drawn, %u waits ran out", variant->name, (unsigned)flips.drawn,
		(unsigned)waits);
	xsdk_log_write("flip480: %s: %u flips; CRTC line at the flip %u to %u, once taken %u to %u, %u taken in the active "
				   "lines (first at %u); line counter %u to %u; up to %u polls",
		variant->name, (unsigned)flips.flips, (unsigned)flips.enter_low, (unsigned)flips.enter_high,
		(unsigned)flips.taken_low, (unsigned)flips.taken_high, (unsigned)flips.active_takes,
		(unsigned)flips.active_line, (unsigned)flips.counter_low, (unsigned)flips.counter_high,
		(unsigned)flips.polls_high);
}

int main(void)
{
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write("flip480: VdQueryVideoMode %ux%u, interlaced %u, widescreen %u, %.3f Hz",
		(unsigned)mode.display_width, (unsigned)mode.display_height, (unsigned)mode.is_interlaced,
		(unsigned)mode.is_widescreen, (double)mode.refresh_rate);
	const NTSTATUS status = xsdk_gpu_open();
	uint32_t width = 0;
	uint32_t height = 0;
	const NTSTATUS display = NT_SUCCESS(status) ? xsdk_display_open(XSDK_DISPLAY_KERNEL, &width, &height) : status;
	volatile uint32_t *const a = xsdk_gpu_alloc(WIDE * SURFACE_ROWS * 4);
	volatile uint32_t *const b = xsdk_gpu_alloc(WIDE * SURFACE_ROWS * 4);
	if (!NT_SUCCESS(display) || !a || !b || !mode.display_width || mode.is_interlaced) {
		xsdk_log_write("flip480: FAILED: GPU 0x%08X, display 0x%08X", (unsigned)status, (unsigned)display);
		return 1;
	}
	const uint32_t v_blank = r[D1CRTC_V_BLANK_START_END];
	active_end = v_blank & 0x1FFF;
	active_first = v_blank >> 16 & 0x1FFF;
	xsdk_log_write("flip480: D1CRTC_V_BLANK_START_END %08X, V_TOTAL %08X: active lines taken as %u to %u",
		(unsigned)v_blank, (unsigned)r[D1CRTC_V_TOTAL], (unsigned)active_first, (unsigned)active_end);
	uint32_t start[WRITTEN];
	for (uint32_t i = 0; i < WRITTEN; i++)
		start[i] = r[written[i]];
	const uint32_t old_pitch = r[D1GRPH_PITCH];
	const uint32_t old_y_end = r[D1GRPH_Y_END];
	const uint32_t old_address = r[D1GRPH_PRIMARY_SURFACE_ADDRESS];
	volatile uint32_t *const buffers[2] = { a, b };
	VdSetGraphicsInterruptCallback(on_interrupt, NULL);
	for (uint32_t i = 0; i < sizeof variants / sizeof variants[0]; i++)
		run(&variants[i], start, &mode, buffers);
	VdSetGraphicsInterruptCallback(0, 0);
	write_scaler(start);
	r[D1GRPH_PITCH] = old_pitch;
	r[D1GRPH_X_END] = old_pitch;
	r[D1GRPH_Y_END] = old_y_end;
	r[UNKNOWN_0A10] = old_address;
	r[D1GRPH_PRIMARY_SURFACE_ADDRESS] = old_address;
	xsdk_display_close();
	xsdk_gpu_free(a);
	xsdk_gpu_free(b);
	xsdk_log_write("flip480: done");
	return 0;
}
