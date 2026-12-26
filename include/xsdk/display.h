#ifndef XSDK_DISPLAY_H
#define XSDK_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "xsdk/kernel.h"

#ifdef __cplusplus
extern "C" {
#endif

// The display controller, which scans a front buffer out to the screen. Take the GPU first (docs/HARDWARE.md).

typedef enum {
	// 1280x720, which the display scales to the console's output, interlaced ones too (480i, 576i, 1080i), through
	// xsdk_present between black bars where the screen is narrower than 16:9 (4:3, 16:10, 5:4).
	XSDK_DISPLAY_720P,
	// The kernel's own front buffer and scaling, 640x480 on the console tested.
	XSDK_DISPLAY_KERNEL,
	// 1920x1080 shown 1:1 where the output is 1920x1080, progressive and widescreen (and the letterbox isn't forced),
	// so nothing is scaled; elsewhere the 720p mode. The size comes back from the open, as with the others.
	XSDK_DISPLAY_1080P,
} XsdkDisplayMode;

// Takes the display and returns the front buffer's size; STATUS_NOT_SUPPORTED where there is none, as in Xenia.
NTSTATUS xsdk_display_open(XsdkDisplayMode mode, uint32_t *width, uint32_t *height);
// The front buffer size xsdk_display_open would give for the mode now, without taking the display: for a swapchain
// made to the size the open will give. The kernel's size where the output is interlaced; 0 by 0 without a display.
void xsdk_display_planned_size(XsdkDisplayMode mode, uint32_t *width, uint32_t *height);

// Whether the kernel's mode is another than when the display opened: a title set one of its own since
// (VdSetDisplayModeOverride, then VdSetDisplayMode). The display then opens again for it.
bool xsdk_display_mode_changed(void);
// xsdk_display_set_mode's width for the mode the settings and the title's own override give now: the override is left
// as it is, for a title that sets it itself (VdSetDisplayModeOverride, with options of its own), and the output is set
// to it.
#define XSDK_DISPLAY_MODE_CURRENT 0xFFFFFFFFu

// Sets the console's output to width x height at refresh_hz, interlaced or progressive, while the title runs, as the
// dashboard's display settings do: no restart, and XAM and the Guide follow it (docs/HARDWARE.md, "Changing the mode
// while a title runs"). 0 by 0 puts the settings' mode back. The title's mode lasts until it ends; the settings are the
// caller's to write. Only with the display closed: with xsdk_present open, xsdk_present_reset does it. The screen is
// black for a moment where the output's timing changes. XSDK_DISPLAY_MODE_CURRENT as the width leaves the override as
// it is and sets the output to the mode it and the settings give, the other values unused. STATUS_NOT_SUPPORTED where
// the kernel doesn't take the mode for this output (its mode then stays as it was), STATUS_INVALID_DEVICE_STATE with
// the display open.
NTSTATUS xsdk_display_set_mode(uint32_t width, uint32_t height, float refresh_hz, bool interlaced);
// A test hook: has xsdk_present letterbox 1280x720 from the next open on any screen, as on a 4:3 one; on a
// widescreen screen the picture shows squashed.
void xsdk_display_force_letterbox(bool force);
// Shows the front buffer at this GPU address, in the tiled k_8_8_8_8 layout xsdk_gpu_resolve writes.
NTSTATUS xsdk_display_show(uint32_t address, uint32_t pitch_pixels);
// The GPU address of the buffer the display scans out now.
uint32_t xsdk_display_shown_address(void);
// Shows XAM's surface again at the kernel's scaling. The title's exit calls it too.
void xsdk_display_close(void);

#ifdef __cplusplus
}
#endif

#endif
