#include <stdint.h>

#include "probe_gpu.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

// What the display shows when a title starts, and whether the CPU can read it: the surface's registers, which of the
// kernel's physical windows map its address, and a sum of its words, before and after xsdk_gpu_open. Started while
// the boot animation plays, the surface is the animation's.

enum {
	POLL_MS = 100,
	POLLS = 30,
	WINDOWS = 4,
};

static void report(const char *when)
{
	volatile const uint32_t *const r = probe_gpu_registers;
	xsdk_log_write(
		"boot_frame: %s: enable %08X, control %08X, surface %08X, pitch %08X, x end %08X, y end %08X, "
		"viewport %08X",
		when, (unsigned)r[D1GRPH_ENABLE], (unsigned)r[D1GRPH_CONTROL], (unsigned)r[D1GRPH_PRIMARY_SURFACE_ADDRESS],
		(unsigned)r[D1GRPH_PITCH], (unsigned)r[D1GRPH_X_END], (unsigned)r[D1GRPH_Y_END],
		(unsigned)r[AVIVO_D1MODE_VIEWPORT_SIZE]);
}

// 64 KB, 16 MB and 4 KB page windows (Xenia's memory map), the last also one page lower.
static uint32_t window(uint32_t physical, uint32_t i)
{
	switch (i) {
	case 0:
		return 0xA0000000u | physical;
	case 1:
		return 0xC0000000u | physical;
	case 2:
		return 0xE0000000u | physical;
	default:
		return 0xE0000000u | (physical - 0x1000u);
	}
}

static void probe_memory(const char *when)
{
	volatile const uint32_t *const r = probe_gpu_registers;
	const uint32_t physical = r[D1GRPH_PRIMARY_SURFACE_ADDRESS];
	const uint32_t pitch = r[D1GRPH_PITCH];
	const uint32_t height = r[D1GRPH_Y_END];
	for (uint32_t i = 0; i < WINDOWS; i++) {
		const uint32_t va = window(physical, i);
		const uint8_t valid = MmIsAddressValid((const void *)va);
		const uint32_t back = valid ? MmGetPhysicalAddress((const void *)va) : 0;
		const uint32_t protect = MmQueryAddressProtect(va);
		xsdk_log_write("boot_frame: %s: %08X valid %u, physical %08X, protect %08X", when, (unsigned)va,
			(unsigned)valid, (unsigned)back, (unsigned)protect);
		if (!valid || back != physical || !pitch || !height)
			continue;
		// Every page of the surface must be valid before it's read.
		const uint32_t bytes = pitch * height * 4;
		uint32_t invalid = 0;
		for (uint32_t offset = 0; offset < bytes; offset += 0x1000)
			invalid += !MmIsAddressValid((const void *)(va + offset));
		if (invalid) {
			xsdk_log_write("boot_frame: %s: %u invalid pages", when, (unsigned)invalid);
			continue;
		}
		volatile const uint32_t *const words = (volatile const uint32_t *)va;
		uint32_t sum = 0, nonzero = 0, opaque_black = 0;
		for (uint32_t w = 0; w < bytes / 4; w++) {
			const uint32_t v = words[w];
			sum = sum * 31 + v;
			nonzero += v != 0;
			opaque_black += v == 0x000000FF || v == 0xFF000000;
		}
		xsdk_log_write("boot_frame: %s: %u words, %u nonzero, %u opaque black, hash %08X, centre %08X", when,
			(unsigned)(bytes / 4), (unsigned)nonzero, (unsigned)opaque_black, (unsigned)sum,
			(unsigned)words[bytes / 8 + pitch / 2]);
	}
}

int main(void)
{
	report("start");
	probe_memory("start");
	uint32_t last = probe_gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS];
	for (uint32_t i = 0; i < POLLS; i++) {
		(void)xsdk_thread_sleep(POLL_MS);
		const uint32_t now = probe_gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS];
		if (now != last) {
			xsdk_log_write("boot_frame: after %u ms the surface is %08X", (unsigned)((i + 1) * POLL_MS), (unsigned)now);
			last = now;
		}
	}
	report("before open");
	probe_memory("before open");
	const NTSTATUS status = xsdk_gpu_open();
	xsdk_log_write("boot_frame: xsdk_gpu_open 0x%08X", (unsigned)status);
	report("after open");
	probe_memory("after open");
	(void)xsdk_thread_sleep(2000);
	report("2 s after open");
	probe_memory("2 s after open");
	xsdk_log_write("boot_frame: done");
	return 0;
}
