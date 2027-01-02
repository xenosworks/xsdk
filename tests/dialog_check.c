#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "bar_scene.h"
#include "probe_gpu.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/xam.h"

// XamShowKeyboardUI, then XamShowMessageBoxUI, over the moving bar, for a person at the console to answer. Each opens
// from the line the dashboard leaves, which froze XAM's UI, whatever launched the title (docs/HARDWARE.md, "XAM's
// dialogs need a line interrupt"). The title ends by itself once both are answered.

enum {
	BUFFERS = 3,
	SWAP_INTERVAL = 1,
	BAR_ARGB = 0xFF00FFFF,
	// The Guide's first opening held a frame up 2.7 s while XAM loaded it (docs/HARDWARE.md).
	BEGIN_TIMEOUT_MS = 5000,
	// The bar alone before each dialog and at the end; XAM refuses a dialog until its UI has closed (docs/HARDWARE.md).
	IDLE_FRAMES = 120,
	// The dashboard's line, and one that XAM's 480 lines reach, which frees a stuck dialog after 10 s.
	DASHBOARD_LINE = 677 << 16 | 676,
	RESCUE_LINE = 453 << 16 | 452,
	RESCUE_FRAMES = 600,
	KEYBOARD_CHARS = 32,
	BUTTONS = 2,
};

typedef enum { KEYBOARD, MESSAGE_BOX, DIALOGS } Dialog;

static const char *const names[DIALOGS] = { "keyboard", "message box" };
static const uint16_t keyboard_title[] = u"dialog_check: the keyboard";
static const uint16_t keyboard_description[] = u"Press Start to accept the text.";
static const uint16_t keyboard_default[] = u"xsdk";
static const uint16_t box_title[] = u"dialog_check: the message box";
static const uint16_t box_text[] = u"Press A on either button.";
static const uint16_t first_button[] = u"First";
static const uint16_t second_button[] = u"Second";
static const uint16_t *const buttons[BUTTONS] = { first_button, second_button };

static uint32_t passed_count;
static uint32_t failed_count;
// XAM writes into these after the call that opens the dialog returns.
static XAM_OVERLAPPED overlapped;
static uint16_t typed[KEYBOARD_CHARS];
static uint32_t pressed = UINT32_MAX;

static void check(const char *subject, const char *what, bool passed)
{
	xsdk_log_write("%s: dialog: the %s %s", passed ? "PASS" : "FAIL", subject, what);
	passed_count += passed;
	failed_count += !passed;
}

static uint32_t elapsed_ms(const struct timespec *start)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000);
}

static uint32_t show(Dialog dialog, uint32_t user)
{
	if (dialog == KEYBOARD)
		return xsdk_xam_keyboard(
			user, keyboard_title, keyboard_description, keyboard_default, typed, KEYBOARD_CHARS, &overlapped);
	return xsdk_xam_message_box(user, box_title, box_text, buttons, BUTTONS, &pressed, &overlapped);
}

static bool answered(Dialog dialog, uint32_t result)
{
	char text[KEYBOARD_CHARS + 1] = { 0 };
	for (uint32_t i = 0; i < KEYBOARD_CHARS; i++)
		text[i] = typed[i] < 0x80 ? (char)typed[i] : '?';
	xsdk_log_write("dialog: result 0x%08X, extended error 0x%08X, text '%s', button %d", (unsigned)result,
		(unsigned)overlapped.extended_error, text, (int)pressed);
	return result == ERROR_SUCCESS && (dialog == KEYBOARD ? typed[0] != 0 : pressed < BUTTONS);
}

// Call once a frame; true as it moves a line the picture hasn't reached for RESCUE_FRAMES.
static bool rescue_line(void)
{
	static uint32_t last_lines;
	static uint32_t stuck_frames;
	const uint32_t line = probe_gpu_registers[D1MODE_VLINE_START_END] & 0xFFFF;
	const uint32_t lines = probe_gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE] & 0xFFFF;
	if (lines != last_lines)
		xsdk_log_write("dialog: the picture has %u lines, the system's is %u", (unsigned)lines, (unsigned)line);
	last_lines = lines;
	stuck_frames = line < lines ? 0 : stuck_frames + 1;
	if (stuck_frames != RESCUE_FRAMES)
		return false;
	xsdk_log_write("dialog: line %u of %u never comes; moved to %u to free XAM", (unsigned)line, (unsigned)lines,
		(unsigned)(RESCUE_LINE & 0xFFFF));
	probe_gpu_registers[D1MODE_VLINE_START_END] = RESCUE_LINE;
	return true;
}

// Presents the bar and opens the dialogs over it in turn; false if a frame couldn't be queued in time.
static bool run_dialogs(const BarScene *scene, uint32_t user)
{
	Dialog dialog = KEYBOARD;
	bool showing = false;
	bool rescued = false;
	uint32_t idle_frames = 0;
	XsdkPresentStats before = { 0 };
	struct timespec opened = { 0 };
	for (uint32_t frame = 0;; frame++) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS)))
			return false;
		bar_scene_draw(scene, frame, address);
		xsdk_present_end();
		rescued |= rescue_line();
		// Asked every frame, as it also takes XAM's notifications.
		const bool ui_open = xsdk_system_ui_open();
		idle_frames = showing || ui_open ? 0 : idle_frames + 1;
		if (idle_frames == IDLE_FRAMES) {
			if (dialog == DIALOGS)
				return true;
			idle_frames = 0;
			rescued = false;
			xsdk_present_stats(&before);
			(void)clock_gettime(CLOCK_MONOTONIC, &opened);
			probe_gpu_registers[D1MODE_VLINE_START_END] = DASHBOARD_LINE;
			const uint32_t returned = show(dialog, user);
			xsdk_log_write("dialog: the %s for user %u returned 0x%08X at frame %u", names[dialog], (unsigned)user,
				(unsigned)returned, (unsigned)frame);
			showing = returned == ERROR_IO_PENDING;
			check(names[dialog], "opened", showing);
			if (!showing)
				dialog++;
		}
		const uint32_t result = showing ? xsdk_xam_wait(&overlapped, 0, NULL) : ERROR_IO_INCOMPLETE;
		if (result == ERROR_IO_INCOMPLETE)
			continue;
		XsdkPresentStats after;
		xsdk_present_stats(&after);
		xsdk_log_write("dialog: the %s closed after %u ms, its surface shown %u times, %u vblanks missed",
			names[dialog], (unsigned)elapsed_ms(&opened), (unsigned)(after.system_frames - before.system_frames),
			(unsigned)(after.missed - before.missed));
		check(names[dialog], "was answered", answered(dialog, result));
		check(names[dialog], "showed in the title's frames' place", after.system_frames > before.system_frames);
		check(names[dialog], "ran without its line being moved", !rescued);
		showing = false;
		dialog++;
	}
}

int main(void)
{
	xsdk_log_write("dialog: accept the keyboard with Start, then press A on the message box");
	const uint32_t start_line = probe_gpu_registers[D1MODE_VLINE_START_END];
	uint32_t user;
	char gamertag[XSDK_XAM_GAMERTAG_BYTES];
	if (xsdk_xam_signed_in_user(&user, gamertag) != ERROR_SUCCESS) {
		xsdk_log_write("dialog: nobody signed in; asking as user 0");
		user = 0;
	}
	BarScene scene;
	uint32_t width = 0;
	uint32_t height = 0;
	const bool presenting = NT_SUCCESS(xsdk_gpu_open()) && bar_scene_open(&scene, BAR_ARGB) &&
		NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height));
	check("title", "opened the GPU, the scene and the display", presenting);
	if (!presenting)
		return 1;
	const bool kept_up = run_dialogs(&scene, user);
	xsdk_present_close();
	// The broken build leaves it moved.
	probe_gpu_registers[D1MODE_VLINE_START_END] = start_line;
	check("title", "queued every frame in time", kept_up);
	bar_scene_close(&scene);
	check("title", "closed the GPU", NT_SUCCESS(xsdk_gpu_close()));
	xsdk_log_write("dialog: %u passed, %u failed", (unsigned)passed_count, (unsigned)failed_count);
	return failed_count != 0;
}
