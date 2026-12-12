#ifndef XSDK_SPLASH_H
#define XSDK_SPLASH_H

#include <stdint.h>

#include "xsdk/kernel.h"

#ifdef __cplusplus
extern "C" {
#endif

// The title's own splash image in place of the vulkan4xenon logo: width by height pixels, row by row, each 0x00RRGGBB,
// at most 1280x720, centred on black. It fades in as the logo does. xsdk_splash_begin reads the pixels
// and keeps none of them: they can go once it returns. NULL goes back to the logo. Call before xsdk_splash_begin.
void xsdk_splash_set_image(const uint32_t *pixels, uint32_t width, uint32_t height);
// Fades the vulkan4xenon logo in over half a second (or the image xsdk_splash_set_image gave), on a thread of its
// own so the caller goes on meanwhile (the first frame waits for the fade to end), and leaves it up. It fades from
// black, or from the frame on screen where that's a 1280x720 one the CPU can read: the boot animation's last frame,
// for a title started while it played;
// the GPU must be open. After the fade, while the title has released the GPU (xsdk_gpu_release: begin releases it, and
// the title's next GPU call takes it back), that thread presents the splash through VdSwap every frame, so XAM's
// notifications show over it. STATUS_NOT_SUPPORTED without a 1280x720 display. xsdk_present_open then takes the display
// over, and the splash stays until its first frame. With the splash up already, it does nothing: a title can put its
// splash up first, and a library that shows the splash itself (vulkan4xenon's vkCreateDevice) keeps it.
NTSTATUS xsdk_splash_begin(void);
// Takes the logo down and closes the display, unless xsdk_present_open has taken it over.
void xsdk_splash_end(void);
// Fades the logo in, holds it until duration_ms have passed and lets the GPU go; call with the GPU closed.
NTSTATUS xsdk_splash_show(uint32_t duration_ms);

#ifdef __cplusplus
}
#endif

#endif
