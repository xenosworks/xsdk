#include "demo.h"

#include <stdlib.h>
#include <string.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/splash.h"
#include "xsdk/texture.h"

enum {
	SPLASH_MS = 1000,
	BUFFERS = 2,
	SWAP_INTERVAL = 1,
	// The Guide's first opening held a frame up 2.7 s (docs/HARDWARE.md, "The Guide, milestone 37").
	BEGIN_TIMEOUT_MS = 5000,
	FENCE_TIMEOUT_MS = 1000,
	CHECK_FRAMES = 3,
	// The halves are compared below the strip and clear of the line between them.
	CHECK_ROW_STEP = 8,
	STRIP_ROWS = 40,
	LINE_PIXELS = 8,
	// A step of colour this small in each channel isn't seen as a difference.
	CHANNEL_TOLERANCE = 16,
};

static const uint32_t check_frames[CHECK_FRAMES] = { 30, 100, 170 };

void demo_quad(float (*corners)[CORNER_FLOATS], const float bounds[4], const float low[4], const float high[4])
{
	static const uint32_t order[QUAD_CORNERS] = { 0, 1, 2, 2, 1, 3 };
	for (uint32_t i = 0; i < QUAD_CORNERS; i++) {
		const bool right = order[i] & 1;
		const bool top = order[i] & 2;
		corners[i][0] = right ? bounds[2] : bounds[0];
		corners[i][1] = top ? bounds[3] : bounds[1];
		for (uint32_t j = 0; j < 4; j++)
			corners[i][2 + j] = (j % 2 ? top : right) ? high[j] : low[j];
	}
}

void demo_write(volatile uint32_t *memory, const void *data, uint32_t size_bytes)
{
	// GPU memory takes volatile 32-bit stores (docs/PITFALLS.md).
	for (uint32_t i = 0; i < size_bytes / 4; i++) {
		uint32_t word;
		memcpy(&word, (const uint8_t *)data + i * 4, 4);
		memory[i] = word;
	}
	xsdk_gpu_invalidate(xsdk_gpu_address(memory), size_bytes);
}

bool demo_wait(void)
{
	const NTSTATUS status = xsdk_gpu_wait(xsdk_gpu_fence(), FENCE_TIMEOUT_MS);
	if (!NT_SUCCESS(status))
		xsdk_log_write("%s: xsdk_gpu_wait failed: 0x%08X", DEMO_NAME, (unsigned)status);
	return NT_SUCCESS(status);
}

static bool same(uint32_t a, uint32_t b)
{
	for (uint32_t shift = 8; shift <= 24; shift += 8) {
		if (abs((int)(a >> shift & 0xFF) - (int)(b >> shift & 0xFF)) > CHANNEL_TOLERANCE)
			return false;
	}
	return true;
}

bool demo_row(uint32_t address, uint32_t width, uint32_t height, uint32_t y, uint32_t *row)
{
	XsdkTexture picture;
	if (width > DEMO_MAX_WIDTH ||
		!NT_SUCCESS(xsdk_texture_init(&picture, XSDK_FORMAT_A8R8G8B8, width, height, 1, true)))
		return false;
	xsdk_texture_attach(&picture, xsdk_present_pixels(address));
	xsdk_texture_download_rows(&picture, 0, y, 1, row, width * 4);
	return true;
}

void demo_compare_halves(uint32_t address, uint32_t width, uint32_t height, uint32_t frame)
{
	static uint32_t row[DEMO_MAX_WIDTH];
	const uint32_t half = width / 2;
	uint32_t compared = 0;
	uint32_t differ = 0;
	for (uint32_t y = STRIP_ROWS; y < height; y += CHECK_ROW_STEP) {
		if (!demo_row(address, width, height, y, row))
			return;
		for (uint32_t x = LINE_PIXELS; x < half - LINE_PIXELS; x++) {
			compared++;
			differ += !same(row[x], row[half + x]);
		}
	}
	const uint32_t tenths = (uint32_t)((uint64_t)differ * 1000 / compared);
	xsdk_log_write("%s: frame %u: the halves differ over %u.%u%% of the picture", DEMO_NAME, (unsigned)frame,
		(unsigned)(tenths / 10), (unsigned)(tenths % 10));
}

static void run(uint32_t width, uint32_t height)
{
	uint32_t checked = 0;
	for (uint32_t frame = 0;; frame++) {
		INPUT_STATE input = { 0 };
		if (XamInputGetState(0, 0, &input) == ERROR_SUCCESS && input.gamepad.buttons & INPUT_GAMEPAD_BACK)
			break;
		uint32_t address;
		const NTSTATUS status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
		if (!NT_SUCCESS(status)) {
			xsdk_log_write("%s: xsdk_present_begin failed: 0x%08X", DEMO_NAME, (unsigned)status);
			return;
		}
		xsdk_gpu_set_target(width, height);
		demo_draw((float)frame / DEMO_FRAMES_A_SECOND, frame);
		xsdk_gpu_resolve(address, width, height, DEMO_CLEAR_ARGB);
		if (checked < CHECK_FRAMES && frame == check_frames[checked] && demo_wait()) {
			demo_check(address, width, height, frame);
			checked++;
		}
		xsdk_present_end();
	}
}

int main(void)
{
	xsdk_log_write("%s: " DEMO_SAYS "; press Back to end", DEMO_NAME);
	const NTSTATUS splash = xsdk_splash_show(SPLASH_MS);
	if (!NT_SUCCESS(splash))
		xsdk_log_write("%s: xsdk_splash_show failed: 0x%08X", DEMO_NAME, (unsigned)splash);
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("%s: xsdk_gpu_open failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return 1;
	}
	if (!demo_make())
		return 1;
	uint32_t width = 0;
	uint32_t height = 0;
	status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	if (!NT_SUCCESS(status)) {
		// The title's exit frees GPU memory and gives the GPU back.
		xsdk_log_write("%s: xsdk_present_open failed: 0x%08X", DEMO_NAME, (unsigned)status);
		return 1;
	}
	run(width, height);
	xsdk_present_close();
#ifdef DEMO_ENDS
	demo_end();
#endif
	status = xsdk_gpu_close();
	if (!NT_SUCCESS(status))
		xsdk_log_write("%s: xsdk_gpu_close failed: 0x%08X", DEMO_NAME, (unsigned)status);
	xsdk_log_write("%s: done", DEMO_NAME);
	return 0;
}
