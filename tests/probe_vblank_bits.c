#include <stdint.h>

#include "probe_gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

// Which interrupt status bits (0x1951) and line counter values the graphics interrupt callback sees, to find the
// vblank on any output; writes no GPU registers. It takes XAM's callback, which nothing gives back, so it opens no GPU
// after (docs/HARDWARE.md, "A title's interrupt callback stops XAM's device").

enum {
	WATCH_MS = 2000,
	STATUS = 0x1951,
	LINE_COUNTER = 0x194C,
	CRTC_STATUS = 0x1827,
	KINDS = 8,
};

typedef struct {
	uint32_t status;
	uint32_t count;
	uint32_t first_line;
	uint32_t last_line;
} Kind;

static Kind kinds[KINDS];
static uint32_t calls;
static uint32_t other_kinds;

static void on_interrupt(uint32_t source, void *context)
{
	(void)context;
	(void)source;
	calls++;
	const uint32_t status = probe_gpu_registers[STATUS];
	const uint32_t line = probe_gpu_registers[LINE_COUNTER];
	for (uint32_t i = 0; i < KINDS; i++) {
		if (kinds[i].count && kinds[i].status != status)
			continue;
		if (!kinds[i].count) {
			kinds[i].status = status;
			kinds[i].first_line = line;
		}
		kinds[i].count++;
		kinds[i].last_line = line;
		return;
	}
	other_kinds++;
}

int main(void)
{
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write("vblank_bits: %ux%u, interlaced %u, widescreen %u, %.3f Hz", (unsigned)mode.display_width,
		(unsigned)mode.display_height, (unsigned)mode.is_interlaced, (unsigned)mode.is_widescreen,
		(double)mode.refresh_rate);
	xsdk_log_write("vblank_bits: before: 1951=%08X 194C=%08X 1827=%08X", (unsigned)probe_gpu_registers[STATUS],
		(unsigned)probe_gpu_registers[LINE_COUNTER], (unsigned)probe_gpu_registers[CRTC_STATUS]);
	VdSetGraphicsInterruptCallback(on_interrupt, 0);
	(void)xsdk_thread_sleep(WATCH_MS);
	VdSetGraphicsInterruptCallback(0, 0);
	xsdk_log_write("vblank_bits: %u calls in %u ms, %u of other kinds", (unsigned)calls, (unsigned)WATCH_MS,
		(unsigned)other_kinds);
	for (uint32_t i = 0; i < KINDS && kinds[i].count; i++)
		xsdk_log_write("vblank_bits: 1951=%08X %u times, line first %u last %u", (unsigned)kinds[i].status,
			(unsigned)kinds[i].count, (unsigned)kinds[i].first_line, (unsigned)kinds[i].last_line);
	return 0;
}
