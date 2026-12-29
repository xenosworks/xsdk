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

// How the display's scaler runs at a 640x480 output: each variant writes the scaler's registers itself, as xsdk's
// display does (src/display.c), shows a calibration picture, then samples the line counter and the interrupt status
// for a while and logs them with the mode and scaler registers. The display opens in the kernel's mode, so xsdk itself
// writes nothing to the scaler; the kernel's values go back at the end.

enum {
	WIDE = 1280,
	TALL = 960,
	SMALL_WIDTH = 640,
	SMALL_HEIGHT = 480,
	HOLD_MS = 2500,
	SETTLE_MS = 300,
	SAMPLE_US = 250000,
	DOUBLE_BUFFER_POLLS = 100000,
	SCALE_ONE_LOG2 = 24,
	BUILT_IN = 0x100,
	TICK = 64,
	WHITE = 0xFFFFFFFF,
	GREY = 0xFF404040,
	RED = 0xFFFF0000,
	GREEN = 0xFF00FF00,
	BLUE = 0xFF0000FF,
	YELLOW = 0xFFFFFF00,
	CORNER = 48,
	MICROSECONDS_PER_SECOND = 1000000,
};

enum {
	D1CRTC_STATUS_POSITION = 0x1809,
	UNKNOWN_1951 = 0x1951,
	R500_D1MODE_V_COUNTER = 0x194C,
	AVIVO_D1SCL_SCALER_TAP_CONTROL = 0x1965,
	UNKNOWN_196C = 0x196C,
	UNKNOWN_196D = 0x196D,
	UNKNOWN_196E = 0x196E,
	UNKNOWN_1970 = 0x1970,
	UNKNOWN_1971 = 0x1971,
	UNKNOWN_1972 = 0x1972,
	AVIVO_D1SCL_UPDATE = 0x1973,
	UNKNOWN_197A = 0x197A,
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
	WRITTEN,
};

static const uint32_t written[WRITTEN] = { AVIVO_D1SCL_SCALER_ENABLE, AVIVO_D1SCL_SCALER_TAP_CONTROL,
	AVIVO_D1MODE_VIEWPORT_SIZE, UNKNOWN_197A, UNKNOWN_196C, UNKNOWN_196D, UNKNOWN_196E, UNKNOWN_1970, UNKNOWN_1971,
	UNKNOWN_1972 };

typedef struct {
	const char *name;
	uint32_t width;
	uint32_t height;
	// Taps less one, horizontal in bits 8-11 and vertical in 0-2; 0 keeps the kernel's.
	uint32_t tap_control;
	bool built_in;
	// The start phases as xsdk works them out, or (taps + 1) / 2 alone.
	bool phase_with_scale;
} Variant;

static const Variant variants[] = {
	{ "kernel: no writes", 0, 0, 0, false, false },
	{ "xsdk: 1280x960 on the 2-tap filter", WIDE, TALL, 0x101, true, true },
	{ "1280x720 on the 2-tap filter", WIDE, 720, 0x101, true, true },
	{ "1280x960, phases without the scale", WIDE, TALL, 0x101, true, false },
	{ "960x720 on the 2-tap filter", 960, 720, 0x101, true, true },
	{ "640x480 on the 2-tap filter", SMALL_WIDTH, SMALL_HEIGHT, 0x101, true, true },
	{ "1280x480 on the 2-tap filter", WIDE, SMALL_HEIGHT, 0x101, true, true },
	{ "640x960 on the 2-tap filter", SMALL_WIDTH, TALL, 0x101, true, true },
};

static volatile uint32_t *const r = probe_gpu_registers;

static void put(volatile uint32_t *pixels, uint32_t pitch, uint32_t x, uint32_t y, uint32_t argb)
{
	pixels[tiled_index(x, y, pitch)] = __builtin_bswap32(argb);
}

// A 1-pixel white border, coloured corner squares, a centre cross, and ticks every 64 pixels along each edge, longer
// every 256.
static void draw(volatile uint32_t *pixels, uint32_t width, uint32_t height)
{
	for (uint32_t y = 0; y < height; y++) {
		for (uint32_t x = 0; x < width; x++) {
			uint32_t argb = GREY;
			const uint32_t tick = x % 256 == 0 || y % 256 == 0 ? 32 : 12;
			if (x == 0 || y == 0 || x == width - 1 || y == height - 1 || x == width / 2 || y == height / 2)
				argb = WHITE;
			else if ((x % TICK == 0 && (y < tick || y >= height - tick)) ||
				(y % TICK == 0 && (x < tick || x >= width - tick)))
				argb = WHITE;
			else if (x < CORNER && y < CORNER)
				argb = RED;
			else if (x >= width - CORNER && y < CORNER)
				argb = GREEN;
			else if (x < CORNER && y >= height - CORNER)
				argb = BLUE;
			else if (x >= width - CORNER && y >= height - CORNER)
				argb = YELLOW;
			put(pixels, width, x, y, argb);
		}
	}
	__asm__ volatile("sync" ::: "memory");
}

static uint32_t scale(uint32_t source, uint32_t output)
{
	return (uint32_t)(((uint64_t)source << SCALE_ONE_LOG2) / output);
}

static uint32_t phase(uint32_t tap_field, uint32_t scale_8_24, bool with_scale)
{
	return ((tap_field + 2) << 15) + (with_scale ? scale_8_24 >> 9 : 0);
}

static void write_scaler(const uint32_t *values)
{
	r[AVIVO_D1SCL_UPDATE] = 0x10000;
	for (uint32_t i = 0; i < WRITTEN; i++)
		r[written[i]] = values[i];
	r[AVIVO_D1SCL_UPDATE] = 0;
}

static void show(uint32_t address, uint32_t pitch, uint32_t height)
{
	r[UNKNOWN_0A10] = address;
	r[UNKNOWN_0A11] = pitch;
	r[D1GRPH_PRIMARY_SURFACE_ADDRESS] = address;
	r[D1GRPH_PITCH] = pitch;
	r[D1GRPH_X_END] = pitch;
	r[D1GRPH_Y_END] = height;
	r[D1CRTC_DOUBLE_BUFFER_CONTROL] = 1;
	for (uint32_t polls = 0; r[D1CRTC_DOUBLE_BUFFER_CONTROL] && polls < DOUBLE_BUFFER_POLLS; polls++)
		;
	r[D1CRTC_DOUBLE_BUFFER_CONTROL] = 0;
}

static uint32_t elapsed_us(const struct timespec *start)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - start->tv_sec) * MICROSECONDS_PER_SECOND + (now.tv_nsec - start->tv_nsec) / 1000);
}

// The line counter's range and how often it wrapped, and how often the status's vblank bit was seen set, over 250 ms.
static void sample(const char *name)
{
	uint32_t low = 0xFFFFFFFF;
	uint32_t high = 0;
	uint32_t wraps = 0;
	uint32_t vblank_reads = 0;
	uint32_t reads = 0;
	uint32_t last = r[R500_D1MODE_V_COUNTER];
	struct timespec start;
	(void)clock_gettime(CLOCK_MONOTONIC, &start);
	while (elapsed_us(&start) < SAMPLE_US) {
		const uint32_t line = r[R500_D1MODE_V_COUNTER];
		low = line < low ? line : low;
		high = line > high ? line : high;
		wraps += line < last;
		last = line;
		vblank_reads += r[UNKNOWN_1951] & 1;
		reads++;
	}
	xsdk_log_write("scaler480: %s: line counter %u to %u, %u wraps in 250 ms; status bit 0 in %u of %u reads", name,
		(unsigned)low, (unsigned)high, (unsigned)wraps, (unsigned)vblank_reads, (unsigned)reads);
}

static void log_ranges(const char *name)
{
	static const uint32_t ranges[][2] = { { 0x1800, 0x1820 }, { 0x1840, 0x1858 }, { 0x1948, 0x1980 } };
	for (uint32_t i = 0; i < sizeof ranges / sizeof ranges[0]; i++) {
		for (uint32_t row = ranges[i][0]; row < ranges[i][1]; row += 8) {
			uint32_t v[8];
			for (uint32_t j = 0; j < 8; j++)
				v[j] = row + j == 0x195F ? 0xDEADDEAD : r[row + j];
			xsdk_log_write("scaler480: %s: %04X: %08X %08X %08X %08X %08X %08X %08X %08X", name, (unsigned)row,
				(unsigned)v[0], (unsigned)v[1], (unsigned)v[2], (unsigned)v[3], (unsigned)v[4], (unsigned)v[5],
				(unsigned)v[6], (unsigned)v[7]);
		}
	}
}

static void run(const Variant *variant, const uint32_t *start, const VIDEO_MODE *mode, uint32_t big, uint32_t small)
{
	if (variant->width) {
		const uint32_t taps = variant->tap_control;
		uint32_t values[WRITTEN];
		values[SCALER_ENABLE] = 1;
		values[SCALER_TAP_CONTROL] = taps;
		values[VIEWPORT_SIZE] = variant->width << 16 | variant->height;
		values[VIEWPORT_WIDTH_QUARTER] = variant->width / 4 - 1;
		values[HORIZONTAL_FILTER] = start[HORIZONTAL_FILTER] | (variant->built_in ? BUILT_IN : 0);
		values[VERTICAL_FILTER] = start[VERTICAL_FILTER] | (variant->built_in ? BUILT_IN : 0);
		values[HORIZONTAL_SCALE] = scale(variant->width, mode->display_width);
		values[VERTICAL_SCALE] = scale(variant->height, mode->display_height);
		values[HORIZONTAL_PHASE] = phase(taps >> 8 & 0xF, values[HORIZONTAL_SCALE], variant->phase_with_scale);
		values[VERTICAL_PHASE] = phase(taps & 0x7, values[VERTICAL_SCALE], variant->phase_with_scale);
		write_scaler(values);
		const bool narrow = variant->width == SMALL_WIDTH;
		show(narrow ? small : big, variant->width, variant->height);
		xsdk_log_write("scaler480: %s: taps %03X, scale %08X by %08X, phases %08X and %08X", variant->name,
			(unsigned)taps, (unsigned)values[HORIZONTAL_SCALE], (unsigned)values[VERTICAL_SCALE],
			(unsigned)values[HORIZONTAL_PHASE], (unsigned)values[VERTICAL_PHASE]);
	}
	(void)xsdk_thread_sleep(SETTLE_MS);
	sample(variant->name);
	log_ranges(variant->name);
	(void)xsdk_thread_sleep(HOLD_MS);
	sample(variant->name);
}

int main(void)
{
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write("scaler480: VdQueryVideoMode %ux%u, interlaced %u, widescreen %u, %.3f Hz, standard %u",
		(unsigned)mode.display_width, (unsigned)mode.display_height, (unsigned)mode.is_interlaced,
		(unsigned)mode.is_widescreen, (double)mode.refresh_rate, (unsigned)mode.video_standard);
	const NTSTATUS status = xsdk_gpu_open();
	uint32_t width = 0;
	uint32_t height = 0;
	const NTSTATUS display = NT_SUCCESS(status) ? xsdk_display_open(XSDK_DISPLAY_KERNEL, &width, &height) : status;
	volatile uint32_t *const big = xsdk_gpu_alloc(WIDE * TALL * 4);
	volatile uint32_t *const small = xsdk_gpu_alloc(SMALL_WIDTH * TALL * 4);
	if (!NT_SUCCESS(display) || !big || !small || !mode.display_width) {
		xsdk_log_write("scaler480: FAILED: GPU 0x%08X, display 0x%08X", (unsigned)status, (unsigned)display);
		return 1;
	}
	uint32_t start[WRITTEN];
	for (uint32_t i = 0; i < WRITTEN; i++)
		start[i] = r[written[i]];
	draw(big, WIDE, TALL);
	draw(small, SMALL_WIDTH, TALL);
	for (uint32_t i = 0; i < sizeof variants / sizeof variants[0]; i++)
		run(&variants[i], start, &mode, xsdk_gpu_address(big), xsdk_gpu_address(small));
	write_scaler(start);
	xsdk_display_close();
	sample("put back");
	xsdk_gpu_free(big);
	xsdk_gpu_free(small);
	xsdk_log_write("scaler480: done");
	return 0;
}
