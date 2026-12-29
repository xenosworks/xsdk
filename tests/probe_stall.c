#include <stdbool.h>
#include <stdint.h>

#include "bar_scene.h"
#include "gpu_private.h"
#include "mode_from_name.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"

// Presents the moving bar as the pacing test does and, once a frame's buffer doesn't come back, logs where the command
// processor stands: its read and write pointers, its indirect buffers and status, and the ring around the read pointer
// (docs/HARDWARE.md, "Composite 480i and 576i"). Named probe_stall_640x576i.xex it runs at 576i
// (tests/mode_from_name.h).

enum {
	FRAMES = 30,
	BEGIN_TIMEOUT_MS = 300,
	DUMP_BEFORE = 48,
	DUMP_AFTER = 16,
	// Xenia's names (xenia:src/xenia/gpu/register_table.inc).
	CP_IB1_BASE = 0x0458,
	CP_IB1_BUFSZ = 0x0459,
	CP_IB2_BASE = 0x045A,
	CP_IB2_BUFSZ = 0x045B,
	CP_STAT = 0x047F,
	STALL_CP_RB_RPTR = 0x01C4,
	STALL_RBBM_STATUS = 0x05D0,
};

static void log_cp(const char *when)
{
	xsdk_log_write("stall: %s: read %04X write %04X, RBBM_STATUS %08X, CP_STAT %08X, IB1 %08X/%X, IB2 %08X/%X", when,
		(unsigned)gpu_registers[STALL_CP_RB_RPTR], (unsigned)gpu_registers[CP_RB_WPTR],
		(unsigned)gpu_registers[STALL_RBBM_STATUS], (unsigned)gpu_registers[CP_STAT],
		(unsigned)gpu_registers[CP_IB1_BASE], (unsigned)gpu_registers[CP_IB1_BUFSZ],
		(unsigned)gpu_registers[CP_IB2_BASE], (unsigned)gpu_registers[CP_IB2_BUFSZ]);
}

static void dump_ring(void)
{
	uint32_t dwords = 0;
	volatile const uint32_t *const ring = xsdk_gpu_debug_ring(&dwords);
	const uint32_t read = gpu_registers[STALL_CP_RB_RPTR];
	for (uint32_t i = 0; i < DUMP_BEFORE + DUMP_AFTER; i += 8) {
		const uint32_t at = (read - DUMP_BEFORE + i) & (dwords - 1);
		xsdk_log_write("stall: ring %04X:%s %08X %08X %08X %08X %08X %08X %08X %08X", (unsigned)at,
			at <= read && read < at + 8 ? "*" : " ", (unsigned)ring[at], (unsigned)ring[(at + 1) & (dwords - 1)],
			(unsigned)ring[(at + 2) & (dwords - 1)], (unsigned)ring[(at + 3) & (dwords - 1)],
			(unsigned)ring[(at + 4) & (dwords - 1)], (unsigned)ring[(at + 5) & (dwords - 1)],
			(unsigned)ring[(at + 6) & (dwords - 1)], (unsigned)ring[(at + 7) & (dwords - 1)]);
	}
}

int main(void)
{
	test_mode_from_name();
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write("stall: %ux%u, interlaced %u, widescreen %u", (unsigned)mode.display_width,
		(unsigned)mode.display_height, (unsigned)mode.is_interlaced, (unsigned)mode.is_widescreen);
	const NTSTATUS status = xsdk_gpu_open();
	BarScene scene;
	const bool opened = NT_SUCCESS(status) && bar_scene_open(&scene, 0xFFFFFFFF);
	uint32_t width = 0;
	uint32_t height = 0;
	const bool presenting = opened && NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, 3, 1, &width, &height));
	xsdk_log_write("stall: GPU 0x%08X, display %ux%u", (unsigned)status, (unsigned)width, (unsigned)height);
	if (!presenting)
		return 1;
	log_cp("open");
	uint32_t frame = 0;
	for (; frame < FRAMES; frame++) {
		uint32_t address = 0;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
			xsdk_log_write("stall: frame %u's buffer didn't come back", (unsigned)frame);
			log_cp("stalled");
			dump_ring();
			break;
		}
		bar_scene_draw(&scene, frame, address);
		xsdk_present_end();
		if (frame < 4)
			log_cp("after a frame");
	}
	XsdkPresentStats stats;
	xsdk_present_stats(&stats);
	xsdk_log_write("stall: %u frames, %u flips, %u vblanks, %u missed", (unsigned)frame, (unsigned)stats.flips,
		(unsigned)stats.vblanks, (unsigned)stats.missed);
	log_cp("end");
	xsdk_present_close();
	bar_scene_close(&scene);
	(void)xsdk_gpu_close_all();
	return 0;
}
