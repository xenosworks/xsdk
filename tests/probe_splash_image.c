#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#include "probe_gpu.h"
#include "tiled_index.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/splash.h"
#include "xsdk/thread.h"

// How long xsdk_splash_begin takes with a title image of the whole screen: it blacks its two buffers and, where it
// fades from the frame on screen, draws the image once into the frame it fades to, all on the caller. Then, the fade
// over, whether the frame on screen is the image: each texel where the tiled layout puts it, its bytes B, G, R, A.

enum {
	WIDTH = 1280,
	HEIGHT = 720,
	HOLD_MS = 1500,
};

static uint32_t now_us(void)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)(now.tv_sec * 1000000 + now.tv_nsec / 1000);
}

int main(void)
{
	uint32_t *const image = malloc(WIDTH * HEIGHT * sizeof *image);
	if (!image)
		return 1;
	for (uint32_t y = 0; y < HEIGHT; y++) {
		for (uint32_t x = 0; x < WIDTH; x++)
			image[y * WIDTH + x] = (x * 255 / (WIDTH - 1)) << 16 | (y * 255 / (HEIGHT - 1)) << 8 | 0x40;
	}
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("splash_image: xsdk_gpu_open 0x%08X", (unsigned)status);
		return 1;
	}
	xsdk_splash_set_image(image, WIDTH, HEIGHT);
	const uint32_t start = now_us();
	status = xsdk_splash_begin();
	xsdk_log_write(
		"splash_image: xsdk_splash_begin 0x%08X after %u us", (unsigned)status, (unsigned)(now_us() - start));
	(void)xsdk_thread_sleep(HOLD_MS);
	const uint32_t address = probe_gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS];
	volatile const uint32_t *const shown = (volatile const uint32_t *)(uintptr_t)(0xC0000000u | address);
	if (!address || !MmIsAddressValid((const void *)shown)) {
		xsdk_log_write("splash_image: surface %08X not readable", (unsigned)address);
	} else {
		uint32_t wrong = 0;
		for (uint32_t y = 0; y < HEIGHT; y++) {
			for (uint32_t x = 0; x < WIDTH; x++) {
				const uint32_t rgb = image[y * WIDTH + x];
				const uint32_t stored = __builtin_bswap32(0xFF000000u | rgb);
				wrong += shown[tiled_index(x, y, WIDTH)] != stored;
			}
		}
		xsdk_log_write("splash_image: %u of %u texels on screen differ from the image", (unsigned)wrong,
			(unsigned)(WIDTH * HEIGHT));
	}
	free(image);
	xsdk_splash_end();
	xsdk_gpu_close();
	return 0;
}
