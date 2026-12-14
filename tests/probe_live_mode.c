#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bar_scene.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"

// Switches the output's mode while the title runs, as the dashboard's display settings do, and opens xsdk_present
// again for it: A steps through the modes, the user opens the Guide over each, Back ends it and puts the settings'
// mode back. The dashboard sets the mode override, then calls VdSetDisplayMode with 0x40000000, then sets its display
// up for the new output (docs/HARDWARE.md, "Changing the mode while a title runs").

uint32_t VdSetDisplayModeOverride(uint32_t width, uint32_t height, float refresh, uint32_t scan, const void *options);

enum {
	BUFFERS = 3,
	SWAP_INTERVAL = 1,
	BAR_ARGB = 0xFFFF8000,
	BEGIN_TIMEOUT_MS = 5000,
	SCAN_INTERLACED = 1,
	SCAN_PROGRESSIVE = 2,
	// D3D and the dashboard pass it; it sets 0x1E4E's bit 0, and the screen went black with xsdk's frames and XAM's.
	// Kept as the output has it, as src/display.c's take_kernel_mode does.
	DISPLAY_FLAG_1E4E = 0x40000000,
	UNKNOWN_1E4E = 0x1E4E,
	XN_SYS_UI = 9,
	NOTIFY_MAX_VERSION = 10,
};

typedef struct {
	const char *name;
	uint32_t width;
	uint32_t height;
	float refresh;
	uint32_t scan;
} Mode;

// Width 0: the override cleared, the settings' mode.
static const Mode modes[] = {
	{ "720p 59.94 Hz", 1280, 720, 59.94f, SCAN_PROGRESSIVE },
	{ "1080i 59.94 Hz", 1920, 1080, 59.94f, SCAN_INTERLACED },
	{ "720p 50 Hz", 1280, 720, 50.0f, SCAN_PROGRESSIVE },
	{ "the settings' mode", 0, 0, 0.0f, 0 },
};

static volatile const uint32_t *const display_registers = (volatile const uint32_t *)0x7FC80000;

static void set_mode(const Mode *mode)
{
	const uint32_t flags = display_registers[UNKNOWN_1E4E] & 1 ? DISPLAY_FLAG_1E4E : 0;
	const uint8_t options[16] = { 0 };
	const uint32_t taken =
		VdSetDisplayModeOverride(mode->width, mode->height, mode->refresh, mode->scan, mode->width ? options : NULL);
	const uint32_t result = VdSetDisplayMode(flags);
	VIDEO_MODE now;
	VdQueryVideoMode(&now);
	xsdk_log_write("live: flags %08X, 1E4E now %08X", (unsigned)flags, (unsigned)display_registers[UNKNOWN_1E4E]);
	xsdk_log_write("live: %s: override %u, VdSetDisplayMode %08X; now %ux%u%s %.3f Hz, widescreen %u", mode->name,
		(unsigned)taken, (unsigned)result, (unsigned)now.display_width, (unsigned)now.display_height,
		now.is_interlaced ? "i" : "p", (double)now.refresh_rate, (unsigned)now.is_widescreen);
}

// The display controller's registers, but for the LUT's data ports, whose reads move its index.

static void dump_display(const char *when)
{
	static const uint32_t ranges[][2] = { { 0x1800, 0x120 }, { 0x1930, 0xD0 }, { 0x1E00, 0x100 } };
	xsdk_log_write("live: registers %s", when);
	for (uint32_t r = 0; r < sizeof ranges / sizeof ranges[0]; r++)
		for (uint32_t base = ranges[r][0]; base < ranges[r][0] + ranges[r][1]; base += 8) {
			char line[160];
			int length = snprintf(line, sizeof line, "live: reg %04X:", (unsigned)base);
			for (uint32_t i = 0; i < 8; i++)
				length += snprintf(
					line + length, sizeof line - (size_t)length, " %08X", (unsigned)display_registers[base + i]);
			xsdk_log_write("%s", line);
		}
}

static bool open_present(void)
{
	uint32_t width = 0;
	uint32_t height = 0;
	const NTSTATUS status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	xsdk_log_write("live: present open %08X, %ux%u", (unsigned)status, (unsigned)width, (unsigned)height);
	return NT_SUCCESS(status);
}

int main(void)
{
	xsdk_log_write("live: A switches the mode, open the Guide over each, Back ends it");
	BarScene scene;
	if (!NT_SUCCESS(xsdk_gpu_open()) || !bar_scene_open(&scene, BAR_ARGB) || !open_present())
		return 1;
	const HANDLE listener = XamNotifyCreateListener(UINT64_MAX, NOTIFY_MAX_VERSION);
	// probe_live_mode_auto.xex runs its steps by itself and logs the registers; otherwise A steps.
	const bool automatic = ExLoadedImageName && strstr(ExLoadedImageName, "_auto");
	uint32_t frame = 0;
	uint32_t next = 0;
	bool a_down = false;
	for (;;) {
		INPUT_STATE input;
		const bool got = XamInputGetState(0, 0, &input) == ERROR_SUCCESS;
		if (got && input.gamepad.buttons & INPUT_GAMEPAD_BACK)
			break;
		// Unattended: a good picture, the present opened again without a mode change, then two changes.
		if (automatic && frame == 180)
			dump_display("shown at the start");
		if (automatic && frame == 200) {
			xsdk_present_close();
			if (!open_present())
				break;
		}
		if (automatic && frame == 380)
			dump_display("after opening again");
		if (automatic && frame == 580)
			dump_display("after 720p");
		if (automatic && frame == 780)
			dump_display("after the settings' mode");
		if (automatic && frame == 800)
			break;
		const bool a =
			(got && (input.gamepad.buttons & INPUT_GAMEPAD_A)) || (automatic && (frame == 400 || frame == 600));
		if (automatic && frame == 600)
			next = sizeof modes / sizeof modes[0] - 1;
		if (a && !a_down) {
			xsdk_present_close();
			set_mode(&modes[next]);
			next = (next + 1) % (sizeof modes / sizeof modes[0]);
			if (!open_present())
				break;
		}
		a_down = a;
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
			xsdk_log_write("live: no frame at %u", (unsigned)frame);
			break;
		}
		bar_scene_draw(&scene, frame, address);
		xsdk_present_end();
		uint32_t id = 0;
		uint32_t param = 0;
		while (listener && XNotifyGetNext(listener, 0, &id, &param))
			if (id == XN_SYS_UI) {
				XsdkPresentStats stats;
				xsdk_present_stats(&stats);
				XsdkGpuStats gpu;
				xsdk_gpu_stats(&gpu);
				xsdk_log_write("live: the Guide %s at frame %u: XAM drew %u, its surface showed %u, %u missed",
					param ? "opened" : "closed", (unsigned)frame, (unsigned)gpu.system_draws,
					(unsigned)stats.system_frames, (unsigned)stats.missed);
			}
		frame++;
	}
	xsdk_present_close();
	set_mode(&modes[sizeof modes / sizeof modes[0] - 1]);
	bar_scene_close(&scene);
	(void)xsdk_gpu_close();
	xsdk_log_write("live: done after %u frames", (unsigned)frame);
	return 0;
}
