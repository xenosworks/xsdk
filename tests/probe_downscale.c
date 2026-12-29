#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "mode_from_name.h"

#include "gpu_private.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/thread.h"

// Which vertical scales of a 1280x720 surface an interlaced output runs with: the line counter on the kernel's own
// mode, then with the 720p mode's plan, then with the surface scaled into fewer and fewer of the output's lines, in the
// middle with the window above and below (docs/HARDWARE.md, "Composite 480i and 576i"). Named
// probe_downscale_640x576i.xex it tries 576i first (tests/mode_from_name.h).

enum {
	WIDTH = 1280,
	HEIGHT = 720,
	SETTLE_MS = 150,
	VIEWPORT_LINE = 0x194C,
	SCALE_ENABLE = 0x1964,
	VERTICAL_SCALE = 0x1971,
	VERTICAL_PHASE = 0x1972,
	UPDATE = 0x1973,
	VERTICAL_PHASE_BOTTOM = 0x1977,
	WINDOW_TOP = 0x1811,
	WINDOW_BOTTOM = 0x1812,
	UPDATE_LOCK = 0x10000,
	TAPS = 2,
};

enum {
	WATCH_NS = 200000000,
};

static bool presenting;

// Whether the line counter wraps in 200 ms, and the highest line it reached; once xsdk_present is open, the vblank
// interrupts its callback counted meanwhile.

static void watch(const char *when)
{
	struct timespec start;
	(void)clock_gettime(CLOCK_MONOTONIC, &start);
	uint32_t highest = 0;
	uint32_t wraps = 0;
	uint32_t last = gpu_registers[VIEWPORT_LINE];
	XsdkPresentStats before;
	xsdk_present_stats(&before);
	for (;;) {
		struct timespec now;
		(void)clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec - start.tv_sec) * 1000000000LL + (now.tv_nsec - start.tv_nsec) > WATCH_NS)
			break;
		const uint32_t line = gpu_registers[VIEWPORT_LINE];
		highest = line > highest ? line : highest;
		wraps += line < last;
		last = line;
	}
	XsdkPresentStats after;
	xsdk_present_stats(&after);
	if (presenting)
		xsdk_log_write("downscale: %s: %u vblanks, system line %08X", when, (unsigned)(after.vblanks - before.vblanks),
			(unsigned)gpu_registers[0x194E]);
	xsdk_log_write(
		"downscale: %s: line counter up to %u, %u wraps in 200 ms, %s; scaler 194A=%X 1964=%X 1961=%08X 196D=%08X "
		"1971=%08X 1972=%08X 1977=%08X 1811=%X 1812=%X",
		when, (unsigned)highest, (unsigned)wraps, wraps ? "running" : "STOPPED", (unsigned)gpu_registers[0x194A],
		(unsigned)gpu_registers[SCALE_ENABLE], (unsigned)gpu_registers[0x1961], (unsigned)gpu_registers[0x196D],
		(unsigned)gpu_registers[VERTICAL_SCALE], (unsigned)gpu_registers[VERTICAL_PHASE],
		(unsigned)gpu_registers[VERTICAL_PHASE_BOTTOM], (unsigned)gpu_registers[WINDOW_TOP],
		(unsigned)gpu_registers[WINDOW_BOTTOM]);
}

static uint32_t phase(uint32_t scale)
{
	return ((TAPS + 1) << 15) + (scale >> 9);
}

static void set_scaled(uint32_t output_height, uint32_t lines, uint32_t scale)
{
	gpu_registers[UPDATE] = UPDATE_LOCK;
	gpu_registers[SCALE_ENABLE] = 1;
	gpu_registers[VERTICAL_SCALE] = scale;
	gpu_registers[VERTICAL_PHASE] = phase(scale) & ~0x1FFu;
	gpu_registers[VERTICAL_PHASE_BOTTOM] = (phase(scale) + (scale >> 8)) & ~0x1FFu;
	gpu_registers[WINDOW_TOP] = (output_height - lines) / 2;
	gpu_registers[WINDOW_BOTTOM] = output_height - lines - (output_height - lines) / 2;
	gpu_registers[UPDATE] = 0;
}

static void set_lines(uint32_t output_height, uint32_t lines)
{
	set_scaled(output_height, lines, (uint32_t)(((uint64_t)HEIGHT << 24) / lines) & ~0x1Fu);
}

int main(void)
{
	test_mode_from_name();
	VIDEO_MODE mode;
	VdQueryRealVideoMode(&mode);
	xsdk_log_write("downscale: %ux%u, interlaced %u, widescreen %u", (unsigned)mode.display_width,
		(unsigned)mode.display_height, (unsigned)mode.is_interlaced, (unsigned)mode.is_widescreen);
	(void)xsdk_thread_sleep(500);
	watch("the kernel's mode");
	uint32_t width = 0;
	uint32_t height = 0;
	if (!NT_SUCCESS(xsdk_gpu_open()) || !NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, 3, 1, &width, &height)) ||
		width != WIDTH || height != HEIGHT) {
		xsdk_log_write("downscale: FAILED: display %ux%u", (unsigned)width, (unsigned)height);
		return 1;
	}
	presenting = true;
	const uint32_t output_height = mode.display_height;
	(void)xsdk_thread_sleep(SETTLE_MS);
	watch("xsdk's plan");
	const uint32_t tries[] = { 720, 700, 640, 600, 576, 540, 480, 432, 400, 362, 0 };
	for (uint32_t i = 0; i < sizeof tries / sizeof tries[0]; i++) {
		const uint32_t lines = tries[i] ? (tries[i] > output_height ? output_height : tries[i]) : output_height;
		set_lines(output_height, lines);
		(void)xsdk_thread_sleep(SETTLE_MS);
		char when[32];
		(void)snprintf(when, sizeof when, "%u lines", (unsigned)lines);
		watch(when);
	}
	set_lines(output_height, output_height);
	(void)xsdk_thread_sleep(SETTLE_MS);
	xsdk_present_close();
	(void)xsdk_gpu_close();
	return 0;
}
