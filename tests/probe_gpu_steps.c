#include <stdint.h>

#include "probe_gpu.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

// Takes xsdk's GPU path a step at a time, waiting on a fence after each and logging the command processor, to find
// the step that never finishes where xsdk's frames stall (docs/HARDWARE.md, "Composite 480i and 576i").

enum {
	STEP_TIMEOUT_MS = 500,
	GREY = 0xFF808080,
};

static uint32_t step;

static bool finish(const char *what)
{
	step++;
	const uint32_t fence = xsdk_gpu_fence();
	const NTSTATUS waited = xsdk_gpu_wait(fence, STEP_TIMEOUT_MS);
	xsdk_log_write("steps: %u %s: fence %u %s; read %08X write %08X, RBBM_STATUS %08X, 01F6 %08X", (unsigned)step, what,
		(unsigned)fence, NT_SUCCESS(waited) ? "landed" : "NOT landed", (unsigned)probe_gpu_registers[CP_RB_RPTR],
		(unsigned)probe_gpu_registers[CP_RB_WPTR], (unsigned)probe_gpu_registers[RBBM_STATUS],
		(unsigned)probe_gpu_registers[UNKNOWN_01F6]);
	return NT_SUCCESS(waited);
}

int main(void)
{
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write("steps: %ux%u, interlaced %u, widescreen %u", (unsigned)mode.display_width,
		(unsigned)mode.display_height, (unsigned)mode.is_interlaced, (unsigned)mode.is_widescreen);
	const NTSTATUS open = xsdk_gpu_open();
	xsdk_log_write("steps: GPU open 0x%08X", (unsigned)open);
	if (!NT_SUCCESS(open))
		return 1;
	bool ok = finish("a fence alone");
	if (ok)
		ok = finish("a second fence");
	const uint32_t sizes[][2] = { { 64, 64 }, { 640, 480 }, { 1280, 720 } };
	for (uint32_t i = 0; ok && i < sizeof sizes / sizeof sizes[0]; i++) {
		const uint32_t w = sizes[i][0];
		const uint32_t h = sizes[i][1];
		volatile uint32_t *const memory = xsdk_gpu_alloc(xsdk_gpu_resolve_bytes(w, h));
		if (!memory)
			break;
		xsdk_gpu_set_target(w, h);
		ok = finish(w == 64 ? "target 64x64" : w == 640 ? "target 640x480" : "target 1280x720");
		if (!ok)
			break;
		xsdk_gpu_resolve(xsdk_gpu_address(memory), w, h, GREY);
		ok = finish(w == 64 ? "resolve 64x64" : w == 640 ? "resolve 640x480" : "resolve 1280x720");
		if (ok)
			xsdk_log_write("steps: first word %08X", (unsigned)memory[0]);
		xsdk_gpu_free(memory);
	}
	const NTSTATUS closed = ok ? xsdk_gpu_close() : xsdk_gpu_close_all();
	xsdk_log_write("steps: close 0x%08X", (unsigned)closed);
	return 0;
}
