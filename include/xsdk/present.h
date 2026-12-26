#ifndef XSDK_PRESENT_H
#define XSDK_PRESENT_H

#include <stdint.h>

#include "xsdk/display.h"
#include "xsdk/kernel.h"

#ifdef __cplusplus
extern "C" {
#endif

// Frames shown at vblank through the graphics interrupt callback, in order, from two to four front buffers.

enum {
	// Four leave two frames waiting to show, so a frame can run two refreshes late without one being missed.
	XSDK_PRESENT_MAX_BUFFERS = 4,
};

typedef struct {
	uint32_t vblanks;
	uint32_t flips;
	// Vblanks where a frame was due and none had finished, so the last one showed again.
	uint32_t missed;
	// Flips whose writes ran past the end of vblank, where they could tear, and the first one's vblank and line.
	uint32_t late;
	uint32_t first_late_vblank;
	uint32_t first_late_line;
	uint32_t first_flip_vblank;
	uint32_t last_flip_vblank;
	// The longest xsdk_present_begin waited for a front buffer to come off screen.
	uint32_t longest_wait_us;
	// Frames that showed XAM's surface in place of the front buffer: the frame under the open Guide, which XAM draws.
	uint32_t system_frames;
} XsdkPresentStats;

// Opens the display in this mode with buffer_count front buffers, 2 to 4; each frame shows for swap_interval vblanks.
// A 720p display the splash holds (xsdk_splash_begin) is taken over, and its logo shows until the first frame. Where
// the screen is narrower than 16:9, the scaler puts each 1280x720 frame across its width in the middle of the output's
// lines, black bars above and below (three quarters of them on a 4:3 screen), as the splash is too.
NTSTATUS xsdk_present_open(
	XsdkDisplayMode mode, uint32_t buffer_count, uint32_t swap_interval, uint32_t *width, uint32_t *height);
// Waits up to timeout_ms for the next front buffer to come off screen, then gives the address to resolve the frame
// into.
NTSTATUS xsdk_present_begin(uint32_t *address, uint32_t timeout_ms);
// The address of the frame in front buffer index, 0 to buffer_count - 1, in the order frames use them, as
// xsdk_present_begin gives it.
uint32_t xsdk_present_buffer_address(uint32_t index);
// The CPU's view of the frame at an address xsdk_present_begin gave.
volatile uint32_t *xsdk_present_pixels(uint32_t address);
// Queues the frame resolved into that buffer; the vblank callback shows it once the GPU has finished it. The frame goes
// through the kernel's swap, so while the Guide is open XAM draws it under the Guide in a surface of XAM's, which shows
// instead. XAM's drawing changes eDRAM: see XsdkGpuStats's system_draws.
void xsdk_present_end(void);
void xsdk_present_stats(XsdkPresentStats *stats);
// Sets the output's mode with the present open (xsdk_display_set_mode: 0 by 0 is the settings' mode) and plans the
// display for it (XSDK_DISPLAY_MODE_CURRENT: the mode the settings and the title's override give now), keeping the
// front buffers, their addresses and the order frames use them, so a frame between xsdk_present_begin and
// xsdk_present_end, or a swapchain's images, stay good. From the thread that presents, or with it held off
// xsdk_present_begin and xsdk_present_end. Frames queued and not yet shown show afterwards, on the new output; the one
// on screen shows again once the display is set up. The screen is black for a moment, as the display closes and opens
// again around the change. width and height give the mode's front buffer size on the new output: where it's another
// than the buffers' (the 1080p mode on or off a 1920x1080 progressive output), the return is
// STATUS_INVALID_DEVICE_STATE and the buffers show scaled as they are; close and open the present for the new size.
// STATUS_NOT_SUPPORTED where the kernel doesn't take the mode, the display as before; STATUS_INVALID_DEVICE_STATE too
// while the splash's logo still shows, before the first frame.
NTSTATUS xsdk_present_reset(
	uint32_t mode_width, uint32_t mode_height, float refresh_hz, bool interlaced, uint32_t *width, uint32_t *height);
// Waits for the queued frames to show, stops flipping, closes the display and frees the buffers.
void xsdk_present_close(void);

#ifdef __cplusplus
}
#endif

#endif
