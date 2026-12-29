#include <stdbool.h>
#include <stdint.h>

#include "probe_gpu.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/splash.h"
#include "xsdk/thread.h"

// The splash's scaler as a title's first display, and once xsdk_present_open takes it over and the first frames show:
// on a 4:3 output both in the window's three quarters of the lines (docs/HARDWARE.md, "Letterboxing in the output's
// window").

enum { WIDTH = 1280, HEIGHT = 720, FADE_WAIT_MS = 1500, FRAMES = 30 };

static volatile uint32_t *const r = probe_gpu_registers;

static void log_regs(const char *when)
{
	xsdk_log_write("splash_lb: %s: 1844=%08X 1848=%08X 184E=%08X 1960=%08X 1961=%08X 1965=%08X 196D=%08X 1971=%08X "
				   "1811=%08X 1812=%08X",
		when, (unsigned)r[0x1844], (unsigned)r[0x1848], (unsigned)r[0x184E], (unsigned)r[0x1960], (unsigned)r[0x1961],
		(unsigned)r[0x1965], (unsigned)r[0x196D], (unsigned)r[0x1971], (unsigned)r[0x1811], (unsigned)r[0x1812]);
}

int main(void)
{
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write("splash_lb: output %ux%u%s, widescreen %u", (unsigned)mode.display_width,
		(unsigned)mode.display_height, mode.is_interlaced ? "i" : "p", (unsigned)mode.is_widescreen);
	if (!NT_SUCCESS(xsdk_gpu_open())) {
		xsdk_log_write("splash_lb: FAILED: GPU open");
		return 1;
	}
	log_regs("before the splash");
	xsdk_splash_begin();
	(void)xsdk_thread_sleep(FADE_WAIT_MS);
	log_regs("the splash up");
	uint32_t width = 0;
	uint32_t height = 0;
	const NTSTATUS status = xsdk_present_open(XSDK_DISPLAY_720P, 2, 1, &width, &height);
	xsdk_log_write("splash_lb: present open 0x%08X at %ux%u", (unsigned)status, (unsigned)width, (unsigned)height);
	if (NT_SUCCESS(status)) {
		log_regs("taken over");
		for (uint32_t i = 0; i < FRAMES; i++) {
			uint32_t address = 0;
			if (!NT_SUCCESS(xsdk_present_begin(&address, 2000)))
				break;
			xsdk_gpu_resolve(address, width, height, 0xFF336699);
			xsdk_present_end();
			if (i == 0) {
				(void)xsdk_thread_sleep(50);
				log_regs("after the first frame");
			}
		}
		(void)xsdk_thread_sleep(200);
		log_regs("after the frames");
		xsdk_present_close();
	}
	(void)xsdk_gpu_close();
	xsdk_log_write("splash_lb: done");
	return 0;
}
