#include <stdbool.h>
#include <stdint.h>

#include "probe_gpu.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/thread.h"

// test_scale's display steps in its order, the scaler logged after each: where the letterboxed present ends up with
// the kernel's scaler in xsdk_test, though a title alone keeps the window.

enum { WIDTH = 1280, HEIGHT = 720, FRAMES = 10, SETTLE_MS = 100, BLACK = 0xFF000000 };

static volatile uint32_t *const r = probe_gpu_registers;

static void log_regs(const char *when)
{
	xsdk_log_write("lbseq: %s: 1844=%08X 1960=%08X 1961=%08X 1965=%08X 196D=%08X 1971=%08X 1811=%08X 1812=%08X", when,
		(unsigned)r[0x1844], (unsigned)r[0x1960], (unsigned)r[0x1961], (unsigned)r[0x1965], (unsigned)r[0x196D],
		(unsigned)r[0x1971], (unsigned)r[0x1811], (unsigned)r[0x1812]);
}

static void present_frames(const char *name)
{
	uint32_t width = 0;
	uint32_t height = 0;
	const NTSTATUS status = xsdk_present_open(XSDK_DISPLAY_720P, 2, 1, &width, &height);
	xsdk_log_write("lbseq: %s: present open 0x%08X, %ux%u", name, (unsigned)status, (unsigned)width, (unsigned)height);
	if (!NT_SUCCESS(status))
		return;
	log_regs("after present open");
	for (uint32_t i = 0; i < FRAMES; i++) {
		uint32_t address = 0;
		if (!NT_SUCCESS(xsdk_present_begin(&address, 1000)))
			break;
		xsdk_gpu_resolve(address, WIDTH, HEIGHT, 0xFF336699);
		xsdk_present_end();
		(void)xsdk_thread_sleep(20);
		log_regs("after a frame");
	}
	(void)xsdk_thread_sleep(SETTLE_MS);
	log_regs("frames done");
	xsdk_present_close();
	(void)xsdk_thread_sleep(SETTLE_MS);
	log_regs("present closed");
}

static void show_once(XsdkDisplayMode mode, const char *name)
{
	uint32_t width = 0;
	uint32_t height = 0;
	const NTSTATUS status = xsdk_display_open(mode, &width, &height);
	xsdk_log_write("lbseq: %s: open 0x%08X, %ux%u", name, (unsigned)status, (unsigned)width, (unsigned)height);
	if (!NT_SUCCESS(status))
		return;
	volatile uint32_t *const pixels = xsdk_gpu_alloc(xsdk_gpu_resolve_bytes(width, height));
	if (pixels) {
		for (uint32_t i = 0; i < xsdk_gpu_resolve_bytes(width, height) / 4; i++)
			pixels[i] = BLACK;
		__asm__ volatile("sync" ::: "memory");
		(void)xsdk_display_show(xsdk_gpu_address(pixels), width);
		(void)xsdk_thread_sleep(SETTLE_MS);
		log_regs("shown");
	}
	xsdk_display_close();
	(void)xsdk_thread_sleep(SETTLE_MS);
	log_regs("closed");
	xsdk_gpu_free(pixels);
}

int main(void)
{
	if (!NT_SUCCESS(xsdk_gpu_open())) {
		xsdk_log_write("lbseq: FAILED: GPU open");
		return 1;
	}
	log_regs("start");
	present_frames("present first");
	show_once(XSDK_DISPLAY_720P, "720p show");
	present_frames("present after a 720p show");
	show_once(XSDK_DISPLAY_KERNEL, "kernel show");
	present_frames("present after a kernel show");
	(void)xsdk_gpu_close();
	xsdk_log_write("lbseq: done");
	return 0;
}
