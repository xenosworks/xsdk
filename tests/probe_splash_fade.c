#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "probe_gpu.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/splash.h"
#include "xsdk/thread.h"

// The splash as a title shows it, the GPU open first, held a few seconds to watch: started while the boot animation
// plays, it fades from the animation's last frame rather than from black.

enum {
	HOLD_MS = 5000,
	SAMPLE_MS = 40,
	SAMPLES = 20,
	// Words of the 1280x720 surface's middle row of tiles and a quarter of the way along, as both laid out.
	SAMPLE_WORDS = 3,
};

static const uint32_t sample_words[SAMPLE_WORDS] = { 1280 * 368, 1280 * 368 + 320, 1280 * 200 + 900 };

// The words of the surface on screen, through the 16 MB page window, as the splash reads the boot frame.
static void sample(const char *when)
{
	const uint32_t address = probe_gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS];
	volatile const uint32_t *const words = (volatile const uint32_t *)(uintptr_t)(0xC0000000u | address);
	if (!address || !MmIsAddressValid((const void *)words)) {
		xsdk_log_write("splash_fade: %s: surface %08X not readable", when, (unsigned)address);
		return;
	}
	xsdk_log_write("splash_fade: %s: surface %08X: %08X %08X %08X", when, (unsigned)address,
		(unsigned)words[sample_words[0]], (unsigned)words[sample_words[1]], (unsigned)words[sample_words[2]]);
}

static uint32_t now_ms(void)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

int main(void)
{
	xsdk_log_write("splash_fade: surface at start %08X", (unsigned)probe_gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS]);
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("splash_fade: xsdk_gpu_open 0x%08X", (unsigned)status);
		return 1;
	}
	sample("before");
	const uint32_t start = now_ms();
	status = xsdk_splash_begin();
	xsdk_log_write("splash_fade: xsdk_splash_begin 0x%08X after %u ms", (unsigned)status, (unsigned)(now_ms() - start));
	char when[16];
	for (uint32_t i = 0; i < SAMPLES; i++) {
		snprintf(when, sizeof when, "%u ms", (unsigned)(now_ms() - start));
		sample(when);
		(void)xsdk_thread_sleep(SAMPLE_MS);
	}
	status = xsdk_splash_show(HOLD_MS);
	xsdk_log_write("splash_fade: xsdk_splash_show 0x%08X after %u ms, surface %08X", (unsigned)status,
		(unsigned)(now_ms() - start), (unsigned)probe_gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS]);
	xsdk_gpu_close();
	return 0;
}
