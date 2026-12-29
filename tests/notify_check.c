// Where XAM puts its notifications over a title's frames: at each of five places (the corners and the middle), over
// 1920x1080 frames on a 1080p output, over 1280x720 frames there, and over 1280x720 frames on a 720p output the title
// sets itself. XAM shows a notification in the display's overlay, which no capture of the front buffer holds, so the
// overlay's registers are logged while each shows, beside the kernel's record of the display, which XAM places it by
// (docs/HARDWARE.md, "XAM places its notifications by the kernel's record"). The frames are grey with a white edge and
// a cross through the middle, to judge the places by on the screen.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "tiled_index.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"

enum {
	BUFFERS = 2,
	SWAP_INTERVAL = 1,
	BEGIN_TIMEOUT_MS = 5000,
	// A notification shows for a few seconds; the next is queued once it's gone.
	HOLD_FRAMES = 420,
	NOTIFY_TYPE = 14,
	ANY_USER = 0xFF,
	HIGH_PRIORITY = 2,
	GREY = 0x404040FF,
	WHITE = 0xFFFFFFFF,
	EDGE = 8,
	// The overlay's registers by index: enable first, the surface's size and its place on the output's source after it
	// (xf86-video-radeonhd:src/rhd_regs.h, D1OVL_ENABLE at 0x6180 to D1OVL_END at 0x61A8).
	OVERLAY_FIRST = 0x1860,
	OVERLAY_COUNT = 11,
	OVERLAY_ENABLE = 0,
	OVERLAY_START = 9,
	OVERLAY_END = 10,
	MAX_OVERLAY_LOGS = 6,
};

typedef struct {
	const char *name;
	uint32_t value;
} Place;

static const Place places[] = { { "top left", 5 }, { "top right", 9 }, { "bottom left", 6 }, { "bottom right", 10 },
	{ "centre", 0 } };

// The display's registers as seen through the GPU's register window (tests/probe_gpu.h).
static volatile const uint32_t *const display_registers = (volatile const uint32_t *)0x7FC80000;

static unsigned passed_count;
static unsigned failed_count;

static void check(const char *name, bool passed)
{
	xsdk_log_write("%s: %s", passed ? "PASS" : "FAIL", name);
	passed_count += passed;
	failed_count += !passed;
}

static void notify(const char *text)
{
	uint16_t wide[64];
	uint32_t i = 0;
	for (; text[i] && i < 63; i++)
		wide[i] = (uint16_t)text[i];
	wide[i] = 0;
	XNotifyQueueUI(NOTIFY_TYPE, ANY_USER, HIGH_PRIORITY, wide, NULL);
}

static void log_record(const char *when)
{
	DISPLAY_INFO info;
	memset(&info, 0, sizeof info);
	VdGetCurrentDisplayInformation(&info);
	const uint32_t *p = info.scaler_parameters;
	xsdk_log_write(
		"notify: the kernel's record %s: front buffer %ux%u, source (%u, %u) to (%u, %u), scaled to %ux%u, filters "
		"%u and %u, window %u %u %u %u, display %ux%u",
		when, (unsigned)info.front_buffer_width, (unsigned)info.front_buffer_height, (unsigned)p[0], (unsigned)p[1],
		(unsigned)p[2], (unsigned)p[3], (unsigned)p[4], (unsigned)p[5], (unsigned)p[6], (unsigned)p[10],
		(unsigned)info.display_window_overscan[0], (unsigned)info.display_window_overscan[1],
		(unsigned)info.display_window_overscan[2], (unsigned)info.display_window_overscan[3],
		(unsigned)info.display_width, (unsigned)info.display_height);
}

static void fill(uint32_t width, uint32_t height)
{
	for (uint32_t b = 0; b < BUFFERS; b++) {
		volatile uint32_t *const pixels = xsdk_present_pixels(xsdk_present_buffer_address(b));
		for (uint32_t y = 0; y < height; y++)
			for (uint32_t x = 0; x < width; x++) {
				const bool edge = x < EDGE || y < EDGE || x >= width - EDGE || y >= height - EDGE;
				const bool cross = (x >= width / 2 - 1 && x <= width / 2) || (y >= height / 2 - 1 && y <= height / 2);
				pixels[tiled_index(x, y, width)] = edge || cross ? WHITE : GREY;
			}
	}
	__asm__ volatile("sync" ::: "memory");
}

// Presents frames while a notification shows, logging the overlay's registers as they change. The overlay's place
// while it was on comes back in start and end, x high.
static bool show(const char *phase, const Place *place, uint32_t *start, uint32_t *end)
{
	uint32_t last[OVERLAY_COUNT] = { 0 };
	uint32_t logged = 0;
	*start = *end = 0;
	for (uint32_t frame = 0; frame < HOLD_FRAMES; frame++) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
			xsdk_log_write("notify: a frame timed out");
			return false;
		}
		xsdk_present_end();
		uint32_t now[OVERLAY_COUNT];
		for (uint32_t i = 0; i < OVERLAY_COUNT; i++)
			now[i] = display_registers[OVERLAY_FIRST + i];
		const bool changed = now[OVERLAY_ENABLE] != last[OVERLAY_ENABLE] || now[OVERLAY_START] != last[OVERLAY_START] ||
			now[OVERLAY_END] != last[OVERLAY_END];
		memcpy(last, now, sizeof last);
		if (!(now[OVERLAY_ENABLE] & 1))
			continue;
		// The widest it gets, as it slides and grows in.
		if (!*end || (now[OVERLAY_END] >> 16) - (now[OVERLAY_START] >> 16) >= (*end >> 16) - (*start >> 16)) {
			*start = now[OVERLAY_START];
			*end = now[OVERLAY_END];
		}
		if (changed && logged++ < MAX_OVERLAY_LOGS)
			xsdk_log_write("notify: %s, %s, frame %u: overlay %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X",
				phase, place->name, (unsigned)frame, (unsigned)now[0], (unsigned)now[1], (unsigned)now[2],
				(unsigned)now[3], (unsigned)now[4], (unsigned)now[5], (unsigned)now[6], (unsigned)now[7],
				(unsigned)now[8], (unsigned)now[9], (unsigned)now[10]);
	}
	return true;
}

// One open of the present: a notification at each place, each in its own part of the frame.
static void run_phase(const char *phase, XsdkDisplayMode mode)
{
	uint32_t width = 0;
	uint32_t height = 0;
	log_record("before the open");
	if (!NT_SUCCESS(xsdk_present_open(mode, BUFFERS, SWAP_INTERVAL, &width, &height))) {
		check("the present opens", false);
		return;
	}
	VIDEO_MODE video;
	memset(&video, 0, sizeof video);
	VdQueryVideoMode(&video);
	xsdk_log_write("notify: %s: %ux%u frames on a %ux%u output", phase, (unsigned)width, (unsigned)height,
		(unsigned)video.display_width, (unsigned)video.display_height);
	fill(width, height);
	bool ran = true;
	for (uint32_t i = 0; ran && i < sizeof places / sizeof places[0]; i++) {
		const Place *place = &places[i];
		XNotifyPositionUI(place->value);
		notify(place->name);
		uint32_t start = 0;
		uint32_t end = 0;
		ran = show(phase, place, &start, &end);
		if (!i)
			log_record("with the first frames shown");
		const uint32_t middle_x = ((start >> 16) + (end >> 16)) / 2;
		const uint32_t middle_y = ((start & 0xFFFF) + (end & 0xFFFF)) / 2;
		xsdk_log_write("notify: %s, %s: overlay from (%u, %u) to (%u, %u), its middle at %u%% across and %u%% down",
			phase, place->name, (unsigned)(start >> 16), (unsigned)(start & 0xFFFF), (unsigned)(end >> 16),
			(unsigned)(end & 0xFFFF), (unsigned)(middle_x * 100 / width), (unsigned)(middle_y * 100 / height));
		// Left or top places in the first half, right or bottom ones in the second, the centre between.
		const bool right = place->value & 8;
		const bool left = place->value & 4;
		const bool bottom = place->value & 2;
		const bool top = place->value & 1;
		const bool across = right ? middle_x > width * 2 / 3
			: left                ? middle_x < width / 3
								  : middle_x > width / 3 && middle_x < width * 2 / 3;
		const bool down = bottom ? middle_y > height * 2 / 3
			: top                ? middle_y < height / 3
								 : middle_y > height / 3 && middle_y < height * 2 / 3;
		char name[96];
		uint32_t n = 0;
		for (const char *s = phase; *s && n < 60; s++)
			name[n++] = *s;
		name[n++] = ',';
		name[n++] = ' ';
		for (const char *s = place->name; *s && n < 94; s++)
			name[n++] = *s;
		name[n] = 0;
		check(name, end != 0 && across && down);
	}
	xsdk_present_close();
	log_record("after the close");
}

int main(void)
{
	xsdk_log_write("notify_check: where XAM's notifications show over the title's frames");
	check("GPU open", NT_SUCCESS(xsdk_gpu_open()));
	run_phase("the 1080p mode", XSDK_DISPLAY_1080P);
	run_phase("the 720p mode", XSDK_DISPLAY_720P);
	if (NT_SUCCESS(xsdk_display_set_mode(1280, 720, 59.94f, false))) {
		run_phase("a 720p output", XSDK_DISPLAY_1080P);
		check("the settings' mode back", NT_SUCCESS(xsdk_display_set_mode(0, 0, 0.0f, false)));
	} else {
		xsdk_log_write("notify_check: the kernel didn't take 1280x720");
	}
	// Where XAM puts them unless told.
	XNotifyPositionUI(2);
	check("GPU close", NT_SUCCESS(xsdk_gpu_close()));
	xsdk_log_write("notify_check: %u passed, %u failed", passed_count, failed_count);
	return failed_count != 0;
}
