#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "bar_scene.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"

// Changes the output's mode while presenting, unattended, with xsdk_present_reset: the settings' mode again (no
// change), 720p from between a frame's xsdk_present_begin and its xsdk_present_end, 1080i, 720p at 50 Hz and the
// settings' mode back, each for STEP_FRAMES frames. The front buffers stay where they were, the frames run on and
// keep their bar, the kernel reports each mode, and the display's registers come back as they were
// (docs/HARDWARE.md, "Changing the mode while a title runs"). For an HDMI output whose settings' mode is 1080i or
// 720p at 60 Hz; the Guide can be opened over any step. Then the 1080p mode, whose front buffer size changes on and
// off a 1920x1080 progressive output: each reset says so, and the frames run on at the old size until the present
// opens again.

enum {
	BUFFERS = 3,
	SWAP_INTERVAL = 1,
	BAR_ARGB = 0xFF0080FF,
	BEGIN_TIMEOUT_MS = 5000,
	STEP_FRAMES = 150,
	// Frames shown in a step, of STEP_FRAMES at one a vblank, past the black moment of the change.
	MIN_STEP_FLIPS = 100,
	MAX_WRONG_LOGGED = 4,
	UNKNOWN_1E4E = 0x1E4E,
	// Opaque mid-grey, as the display reads a word.
	GREY = 0x808080FF,
};

typedef struct {
	const char *name;
	uint32_t width;
	uint32_t height;
	float refresh;
	bool interlaced;
	// Reset between the frame's begin and end.
	bool mid_frame;
	// The title sets the override itself, with options of its own, and resets to XSDK_DISPLAY_MODE_CURRENT.
	bool own_override;
} Step;

// 0 by 0: the settings' mode.
static const Step steps[] = {
	{ "the settings' mode, unchanged", 0, 0, 0.0f, false, false, false },
	{ "720p 59.94 Hz, mid-frame", 1280, 720, 59.94f, false, true, false },
	{ "1080i 59.94 Hz", 1920, 1080, 59.94f, true, false, false },
	{ "720p 50 Hz", 1280, 720, 50.0f, false, false, false },
	{ "1080i 59.94 Hz, the title's own override", 1920, 1080, 59.94f, true, false, true },
	{ "the settings' mode back", 0, 0, 0.0f, false, false, false },
};

// The display's registers that set the output and the scaler, but for counters, status bits (0x1949 and 0x1974 read
// 0, 1 or 3 by timing) and xsdk's own line (0x194E), which probe_live_mode saw change and come back across the modes.
static const uint16_t compared[] = { 0x1800, 0x1801, 0x1804, 0x1805, 0x180C, 0x194B, 0x1960, 0x1961, 0x1962, 0x1963,
	0x1964, 0x1965, 0x1966, 0x1967, 0x1968, 0x1969, 0x196A, 0x196B, 0x196C, 0x196D, 0x196E, 0x196F, 0x1970, 0x1971,
	0x1972, 0x1973, 0x1975, 0x1976, 0x1977, UNKNOWN_1E4E };
enum {
	COMPARED = sizeof compared / sizeof compared[0],
};

static volatile const uint32_t *const display_registers = (volatile const uint32_t *)0x7FC80000;

static uint32_t passed_count;
static uint32_t failed_count;

static void check(const char *name, bool passed)
{
	xsdk_log_write("%s: %s", passed ? "PASS" : "FAIL", name);
	passed_count += passed;
	failed_count += !passed;
}

static void read_registers(uint32_t *values)
{
	for (uint32_t i = 0; i < COMPARED; i++)
		values[i] = display_registers[compared[i]];
}

static bool same_registers(const uint32_t *before, const uint32_t *after)
{
	bool same = true;
	for (uint32_t i = 0; i < COMPARED; i++) {
		if (before[i] == after[i])
			continue;
		xsdk_log_write(
			"mode: register %04X was %08X, now %08X", (unsigned)compared[i], (unsigned)before[i], (unsigned)after[i]);
		same = false;
	}
	return same;
}

// What the 1080p mode's frames show, so the screen tells they're up: the moving bar in 1280x720 ones; 1920x1080 ones,
// which the bar doesn't fit, filled grey as they open.
static const BarScene *bar;
static uint32_t bar_frame;
static bool grey_frames;

// Presents frames frames at the open present's size, without checking them; false if one timed out.
static bool run_frames(uint32_t frames)
{
	for (uint32_t i = 0; i < frames; i++) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
			xsdk_log_write("mode: a frame timed out");
			return false;
		}
		if (!grey_frames)
			bar_scene_draw(bar, bar_frame++, address);
		xsdk_present_end();
	}
	return true;
}

// The 1080p mode's reset to an output where its front buffer is another size: 0xC0000184 and the new size, and frames
// still flip at the old size.
static bool resized_reset(const char *name, uint32_t width, uint32_t height, float refresh, bool interlaced,
	uint32_t buffer_width, uint32_t new_width)
{
	XsdkPresentStats before;
	xsdk_present_stats(&before);
	uint32_t reset_width = 0;
	uint32_t reset_height = 0;
	const NTSTATUS reset = xsdk_present_reset(width, height, refresh, interlaced, &reset_width, &reset_height);
	const bool ran = run_frames(STEP_FRAMES);
	XsdkPresentStats after;
	xsdk_present_stats(&after);
	xsdk_log_write("mode: 1080p mode, %ux%u buffers, reset to %s: 0x%08X, %ux%u; %u flips after, %u missed",
		(unsigned)buffer_width, buffer_width == 1920 ? 1080u : 720u, name, (unsigned)reset, (unsigned)reset_width,
		(unsigned)reset_height, (unsigned)(after.flips - before.flips), (unsigned)(after.missed - before.missed));
	return reset == STATUS_INVALID_DEVICE_STATE && reset_width == new_width && ran &&
		after.flips - before.flips >= MIN_STEP_FLIPS;
}

static bool open_1080p_mode(uint32_t expected_width)
{
	uint32_t width = 0;
	uint32_t height = 0;
	const NTSTATUS status = xsdk_present_open(XSDK_DISPLAY_1080P, BUFFERS, SWAP_INTERVAL, &width, &height);
	xsdk_log_write("mode: the 1080p mode opened: 0x%08X, %ux%u", (unsigned)status, (unsigned)width, (unsigned)height);
	grey_frames = NT_SUCCESS(status) && width != BAR_FRAME_WIDTH;
	for (uint32_t b = 0; grey_frames && b < BUFFERS; b++) {
		volatile uint32_t *const pixels = xsdk_present_pixels(xsdk_present_buffer_address(b));
		for (uint32_t i = 0; i < xsdk_gpu_resolve_bytes(width, height) / 4; i++)
			pixels[i] = GREY;
	}
	__asm__ volatile("sync" ::: "memory");
	return NT_SUCCESS(status) && width == expected_width;
}

static bool mode_is(const Step *step, const VIDEO_MODE *settings)
{
	VIDEO_MODE now;
	VdQueryVideoMode(&now);
	const bool cleared = !step->width;
	const uint32_t width = cleared ? settings->display_width : step->width;
	const uint32_t height = cleared ? settings->display_height : step->height;
	const bool interlaced = cleared ? settings->is_interlaced != 0 : step->interlaced;
	const float refresh = cleared ? settings->refresh_rate : step->refresh;
	const float off = now.refresh_rate - refresh;
	xsdk_log_write("mode: %s: the kernel reports %ux%u%s at %.3f Hz", step->name, (unsigned)now.display_width,
		(unsigned)now.display_height, now.is_interlaced ? "i" : "p", (double)now.refresh_rate);
	return now.display_width == width && now.display_height == height && (now.is_interlaced != 0) == interlaced &&
		off < 0.05f && off > -0.05f;
}

int main(void)
{
	xsdk_log_write("mode: changing the output's mode while presenting, unattended");
	const NTSTATUS status = xsdk_gpu_open();
	BarScene scene;
	bar = &scene;
	const bool opened = NT_SUCCESS(status) && bar_scene_open(&scene, BAR_ARGB);
	uint32_t width = 0;
	uint32_t height = 0;
	const bool presenting =
		opened && NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height));
	check("mode: GPU, scene and present open", presenting);
	if (!presenting)
		return 1;
	VIDEO_MODE settings;
	VdQueryVideoMode(&settings);
	uint32_t addresses[BUFFERS];
	for (uint32_t i = 0; i < BUFFERS; i++)
		addresses[i] = xsdk_present_buffer_address(i);
	uint32_t first_registers[COMPARED] = { 0 };
	const uint32_t flag = display_registers[UNKNOWN_1E4E] & 1;

	uint32_t frame = 0;
	uint32_t wrong = 0;
	bool kept_up = true;
	bool resets_ok = true;
	bool modes_ok = true;
	bool buffers_kept = true;
	bool steps_flipped = true;
	bool flag_kept = true;
	uint32_t step_flips = 0;
	for (uint32_t step = 0; step <= sizeof steps / sizeof steps[0] && kept_up; step++) {
		for (uint32_t i = 0; i < STEP_FRAMES; i++, frame++) {
			uint32_t address;
			if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
				xsdk_log_write("mode: frame %u timed out", (unsigned)frame);
				kept_up = false;
				break;
			}
			if (frame > BUFFERS && !bar_scene_holds(&scene, xsdk_present_pixels(address), frame - BUFFERS)) {
				if (wrong < MAX_WRONG_LOGGED)
					bar_scene_log_miss(&scene, xsdk_present_pixels(address), frame - BUFFERS, "mode");
				wrong++;
			}
			bar_scene_draw(&scene, frame, address);
			const bool last = i == STEP_FRAMES - 1 && step < sizeof steps / sizeof steps[0];
			const Step *const next = last ? &steps[step] : NULL;
			if (!next || !next->mid_frame)
				xsdk_present_end();
			if (next) {
				XsdkPresentStats stats;
				xsdk_present_stats(&stats);
				const uint32_t flips = stats.flips - step_flips;
				xsdk_log_write(
					"mode: frame %u: %u flips in the step before (%u in all, %u vblanks), %u missed, %u late, "
					"XAM's surface %u times so far",
					(unsigned)frame, (unsigned)flips, (unsigned)stats.flips, (unsigned)stats.vblanks,
					(unsigned)stats.missed, (unsigned)stats.late, (unsigned)stats.system_frames);
				steps_flipped = steps_flipped && flips >= MIN_STEP_FLIPS;
				if (!step)
					read_registers(first_registers);
				uint32_t reset_width = 0;
				uint32_t reset_height = 0;
				// As a title that picks the HDMI timing itself: options dword 0 = 0x10, byte 0x0C the timing, 0 here.
				static const uint32_t own_options[4] = { 0x10, 0, 0, 0 };
				if (next->own_override)
					(void)VdSetDisplayModeOverride(
						next->width, next->height, next->refresh, next->interlaced ? 1 : 2, own_options);
				const NTSTATUS reset = xsdk_present_reset(next->own_override ? XSDK_DISPLAY_MODE_CURRENT : next->width,
					next->height, next->refresh, next->interlaced, &reset_width, &reset_height);
				xsdk_log_write("mode: reset to %s: 0x%08X, %ux%u", next->name, (unsigned)reset, (unsigned)reset_width,
					(unsigned)reset_height);
				resets_ok = resets_ok && NT_SUCCESS(reset) && reset_width == width && reset_height == height;
				modes_ok = mode_is(next, &settings) && modes_ok;
				for (uint32_t b = 0; b < BUFFERS; b++)
					buffers_kept = buffers_kept && xsdk_present_buffer_address(b) == addresses[b];
				flag_kept = flag_kept && (display_registers[UNKNOWN_1E4E] & 1) == flag;
				xsdk_present_stats(&stats);
				step_flips = stats.flips;
			}
			if (next && next->mid_frame)
				xsdk_present_end();
		}
	}
	XsdkPresentStats stats;
	xsdk_present_stats(&stats);
	check("mode: every reset succeeded at the buffers' size", resets_ok);
	check("mode: the kernel reports each mode", modes_ok);
	check("mode: the front buffers stayed where they were", buffers_kept);
	check("mode: every frame queued in time", kept_up);
	check("mode: the frames showed in every step", steps_flipped && stats.flips - step_flips >= MIN_STEP_FLIPS);
	check("mode: every frame resolved with its bar", wrong == 0);
	check("mode: 0x1E4E's bit 0 stayed as the output had it", flag_kept);
	uint32_t last_registers[COMPARED];
	read_registers(last_registers);
	check("mode: the display's registers came back in the settings' mode",
		same_registers(first_registers, last_registers));
	xsdk_present_close();
	// The 1080p mode: 1280x720 at 1080i, reset to 1080p; then 1920x1080 at 1080p, reset to 720p; then 1920x1080 again,
	// reset to the settings' mode; each closed and opened again at the new size as a title would.
	bool resized = open_1080p_mode(1280) && resized_reset("1080p", 1920, 1080, 59.94f, false, 1280, 1920);
	xsdk_present_close();
	resized = resized && open_1080p_mode(1920) && resized_reset("720p", 1280, 720, 59.94f, false, 1920, 1280);
	xsdk_present_close();
	resized = resized && NT_SUCCESS(xsdk_display_set_mode(1920, 1080, 59.94f, false)) && open_1080p_mode(1920) &&
		resized_reset("the settings' mode", 0, 0, 0.0f, false, 1920, 1280);
	xsdk_present_close();
	check("mode: the 1080p mode's resets say its size changed, and its frames run on", resized);
	// Back on the settings' mode already; with the display closed, as a title leaving would.
	check("mode: the settings' mode with the display closed", NT_SUCCESS(xsdk_display_set_mode(0, 0, 0.0f, false)));
	bar_scene_close(&scene);
	check("mode: GPU close", NT_SUCCESS(xsdk_gpu_close()));
	xsdk_log_write("mode: %u passed, %u failed", (unsigned)passed_count, (unsigned)failed_count);
	return failed_count != 0;
}
