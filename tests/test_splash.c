#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#include "tests.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/splash.h"
#include "xsdk/thread.h"

enum {
	IMAGE_WIDTH = 640,
	IMAGE_HEIGHT = 360,
	// xsdk_splash_begin fades the image in over half a second, as it does the logo, on a thread of its own.
	FADE_MS = 500,
	// Long enough for several of the splash's frames, 20 ms apart.
	FRAMES_MS = 200,
};

static uint32_t elapsed_ms(const struct timespec *start)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000);
}

// A title's own splash image: begin returns while it fades in, the title's pixels can go at once, it stays up once
// the fade is over, a second begin (a library's, as vulkan4xenon's vkCreateDevice
// makes) keeps it, and its end gives the screen back.
void test_splash(void)
{
	const NTSTATUS status = xsdk_gpu_open();
	check("splash: GPU open", NT_SUCCESS(status));
	if (!NT_SUCCESS(status))
		return;
	uint32_t *pixels = malloc(IMAGE_WIDTH * IMAGE_HEIGHT * sizeof *pixels);
	const bool allocated = pixels != NULL;
	for (uint32_t y = 0; allocated && y < IMAGE_HEIGHT; y++) {
		for (uint32_t x = 0; x < IMAGE_WIDTH; x++)
			pixels[y * IMAGE_WIDTH + x] = (x * 255 / IMAGE_WIDTH) << 16 | (y * 255 / IMAGE_HEIGHT) << 8 | 0x40;
	}
	const uint32_t before = xsdk_display_shown_address();
	xsdk_splash_set_image(pixels, IMAGE_WIDTH, IMAGE_HEIGHT);
	struct timespec start;
	(void)clock_gettime(CLOCK_MONOTONIC, &start);
	const NTSTATUS begun = xsdk_splash_begin();
	const uint32_t taken_ms = elapsed_ms(&start);
	// begin keeps none of the pixels: they go while the fade runs, as the host's do.
	xsdk_splash_set_image(NULL, 0, 0);
	free(pixels);
	check("splash: begin returns while the image fades in", allocated && NT_SUCCESS(begun) && taken_ms < FADE_MS);
	(void)xsdk_thread_sleep(FADE_MS + 100);
	const uint32_t shown = xsdk_display_shown_address();
	check("splash: once the fade is over the image stays on screen", shown != before && shown != 0);
	// Released by begin, the splash's frames go through VdSwap (for XAM's notifications); the title's next GPU call
	// stops them, and a release lets them go on.
	XsdkGpuStats first;
	XsdkGpuStats then;
	xsdk_gpu_stats(&first);
	(void)xsdk_thread_sleep(FRAMES_MS);
	xsdk_gpu_stats(&then);
	check("splash: released, its frames go through VdSwap", then.swaps > first.swaps);
	(void)xsdk_gpu_wait(xsdk_gpu_fence(), FRAMES_MS);
	xsdk_gpu_stats(&first);
	(void)xsdk_thread_sleep(FRAMES_MS);
	xsdk_gpu_stats(&then);
	check("splash: the title's GPU call stops them", then.swaps == first.swaps);
	xsdk_gpu_release();
	xsdk_gpu_stats(&first);
	(void)xsdk_thread_sleep(FRAMES_MS);
	xsdk_gpu_stats(&then);
	check("splash: released again, they go on", then.swaps > first.swaps);
	check("splash: a second begin while it's up leaves it up",
		NT_SUCCESS(xsdk_splash_begin()) && xsdk_display_shown_address() == shown);
	xsdk_splash_end();
	check("splash: its end gives the screen back", xsdk_display_shown_address() == before);
	check("splash: GPU close", NT_SUCCESS(xsdk_gpu_close()));
}
