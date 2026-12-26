#include "xsdk/splash.h"

#include <altivec.h>
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gpu_private.h"
#include "splash_image.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

enum {
	BUFFERS = 2,
	FADE_MS = 500,
	// Longer than a 60 Hz frame, so the buffer shown before the last one is off screen by the time it's rewritten.
	FRAME_MS = 20,
	// Where the fade runs: core 1 second thread, which a title start leaves free.
	FADE_HARDWARE_THREAD = 3,
	// The longest a frame's swap is waited for: XAM's first drawing of its UI held a frame 2.7 s (docs/HARDWARE.md,
	// "The Guide shows through VdSwap").
	FRAME_FENCE_TIMEOUT_MS = 5000,
	BLACK_RGB = 0x000000,
	OPAQUE = 0xFF000000,
	PIXEL_BYTES_LOG2 = 2,
	// The kernel's window of 16 MB pages, through which a title reads memory the system allocated: the boot
	// animation's frame among it (docs/HARDWARE.md, "The splash fades from the boot animation's last frame").
	LARGE_PAGE_WINDOW = 0xC0000000,
	PHYSICAL_LIMIT = 0x20000000,
	SMALL_PAGE_BYTES = 0x1000,
	VECTOR_BYTES = 16,
	CACHE_LINE_BYTES = 128,
};

typedef struct {
	volatile uint32_t *buffers[BUFFERS];
	// The display is open for the logo, and whether xsdk_present_open has taken it over.
	bool up;
	bool handed_over;
	// The fade runs on a thread of its own, so the title goes on starting meanwhile (vulkan4xenon's vkCreateDevice
	// puts the splash up and then sets the GPU up): it's waited for before the display is handed over or closed.
	bool fading;
	pthread_t fader;
	NTSTATUS faded;
	// After the fade the thread swaps frames of the splash while the title lets it (run_frames), until told to stop.
	volatile bool stop;
	// The buffer the fade ended on.
	uint32_t shown;
	// The image the fade draws: the title's (xsdk_splash_set_image) as begin found it, or none for the logo. The title
	// may free its pixels once begin returns, while the fade goes on, so a fade on its thread draws from a copy.
	const uint32_t *pixels;
	uint32_t width;
	uint32_t height;
	uint32_t *copy;
	// For a fade from the frame on screen before the splash: a copy of that frame, and the splash at full brightness,
	// both laid out as the splash's buffers are. NULL for a fade from black.
	uint32_t *from;
	uint32_t *to;
} Splash;

static Splash splash;

// The title's image (xsdk_splash_set_image), or none for the logo.
static struct {
	const uint32_t *pixels;
	uint32_t width;
	uint32_t height;
} image;

void xsdk_splash_set_image(const uint32_t *pixels, uint32_t width, uint32_t height)
{
	if (pixels && (width == 0 || height == 0 || width > SPLASH_WIDTH || height > SPLASH_HEIGHT))
		pixels = NULL;
	image.pixels = pixels;
	image.width = pixels ? width : 0;
	image.height = pixels ? height : 0;
}

// A front buffer stores each pixel's bytes B, G, R, A, as resolves write them (docs/HARDWARE.md).
static uint32_t as_stored(uint32_t rgb, uint32_t level)
{
	const uint32_t red = (rgb >> 16 & 0xFF) * level / 255;
	const uint32_t green = (rgb >> 8 & 0xFF) * level / 255;
	const uint32_t blue = (rgb & 0xFF) * level / 255;
	return __builtin_bswap32(OPAQUE | red << 16 | green << 8 | blue);
}

static void fill_black(volatile uint32_t *pixels)
{
	const vector unsigned int black = vec_splats(as_stored(BLACK_RGB, 0));
	vector unsigned int *const out = (vector unsigned int *)(uintptr_t)pixels;
	const uint32_t vectors = xsdk_gpu_resolve_bytes(SPLASH_WIDTH, SPLASH_HEIGHT) / VECTOR_BYTES;
	for (uint32_t i = 0; i < vectors; i++)
		out[i] = black;
}

// Where each of a row's texels is, in words, in the tiled layout's first row: a texel's offset is its column's and its
// row's added, which share only the tile's number, with the row's pipe bit flipped in, the one field both have a say
// in (xsdk_tiled_2d). A call and three divisions for each texel of a 1280x720 image took 20 ms.
enum { PIPE_BITS = 3 << 6 };
static uint32_t column_offsets[SPLASH_WIDTH];

static void find_columns(void)
{
	if (column_offsets[SPLASH_WIDTH - 1])
		return;
	for (uint32_t x = 0; x < SPLASH_WIDTH; x++)
		column_offsets[x] = xsdk_tiled_2d(x, 0, SPLASH_WIDTH, PIXEL_BYTES_LOG2);
}

// The title's image, centred, at a brightness from 0 to 255; the buffer is black around it already.
static void draw_image(volatile uint32_t *pixels, uint32_t level)
{
	const uint32_t left = (SPLASH_WIDTH - splash.width) / 2;
	const uint32_t top = (SPLASH_HEIGHT - splash.height) / 2;
	// Each component at the level, as as_stored scales it.
	uint8_t scaled[256];
	for (uint32_t value = 0; value < 256; value++)
		scaled[value] = (uint8_t)(value * level / 255);
	find_columns();
	const uint32_t *const columns = column_offsets + left;
	for (uint32_t y = 0; y < splash.height; y++) {
		const uint32_t *row = splash.pixels + y * splash.width;
		const uint32_t row_offset = xsdk_tiled_2d(0, top + y, SPLASH_WIDTH, PIXEL_BYTES_LOG2);
		const uint32_t base = row_offset & ~(uint32_t)PIPE_BITS;
		const uint32_t pipe = row_offset & PIPE_BITS;
		for (uint32_t x = 0; x < splash.width; x++) {
			const uint32_t rgb = row[x];
			// The bytes B, G, R, A in memory order.
			pixels[((columns[x] + base) ^ pipe) >> PIXEL_BYTES_LOG2] = (uint32_t)scaled[rgb & 0xFF] << 24 |
				(uint32_t)scaled[rgb >> 8 & 0xFF] << 16 | (uint32_t)scaled[rgb >> 16 & 0xFF] << 8 | OPAQUE >> 24;
		}
	}
	__asm__ volatile("sync" ::: "memory");
}

// The logo's coloured pixels at a brightness from 0 to 255; its black ones are already black.
static void draw_logo(volatile uint32_t *pixels, uint32_t level)
{
	uint32_t pixel = 0;
	for (uint32_t i = 0; i < SPLASH_RUNS; i++) {
		const uint32_t rgb = splash_palette[splash_runs[i] >> 16];
		const uint32_t count = splash_runs[i] & 0xFFFF;
		if (rgb == BLACK_RGB) {
			pixel += count;
			continue;
		}
		const uint32_t stored = as_stored(rgb, level);
		for (uint32_t end = pixel + count; pixel < end; pixel++) {
			const uint32_t x = pixel % SPLASH_WIDTH;
			const uint32_t y = pixel / SPLASH_WIDTH;
			pixels[xsdk_tiled_2d(x, y, SPLASH_WIDTH, PIXEL_BYTES_LOG2) >> PIXEL_BYTES_LOG2] = stored;
		}
	}
	__asm__ volatile("sync" ::: "memory");
}

// A copy of the surface the display showed when it opened, where that's a 1280x720 one the CPU can read whole: the
// boot animation's last frame, for a title started while it played. The display shows it and the splash's buffers
// through the same D1GRPH_CONTROL, so its layout is theirs, and it's copied word for word. NULL otherwise: XAM's
// black 640x480 surface at a title's start from a dashboard.
static uint32_t *capture_opened_on(void)
{
	uint32_t address = 0;
	uint32_t pitch = 0;
	uint32_t height = 0;
	xsdk_display_opened_on(&address, &pitch, &height);
	if (!address || address >= PHYSICAL_LIMIT || pitch != SPLASH_WIDTH || height != SPLASH_HEIGHT)
		return NULL;
	const uint32_t bytes = xsdk_gpu_resolve_bytes(SPLASH_WIDTH, SPLASH_HEIGHT);
	const uint8_t *const shown = (const uint8_t *)(uintptr_t)(LARGE_PAGE_WINDOW | address);
	for (uint32_t offset = 0; offset < bytes; offset += SMALL_PAGE_BYTES) {
		if (!MmIsAddressValid(shown + offset) || MmGetPhysicalAddress(shown + offset) != address + offset)
			return NULL;
	}
	void *copy = NULL;
	if (posix_memalign(&copy, CACHE_LINE_BYTES, bytes))
		return NULL;
	memcpy(copy, shown, bytes);
	xsdk_log_write("splash: fading from the surface at 0x%08X", (unsigned)address);
	return copy;
}

// The splash at full brightness, for a fade from another frame.
static uint32_t *draw_target(void)
{
	void *target = NULL;
	if (posix_memalign(&target, CACHE_LINE_BYTES, xsdk_gpu_resolve_bytes(SPLASH_WIDTH, SPLASH_HEIGHT)))
		return NULL;
	fill_black(target);
	if (splash.pixels)
		draw_image(target, 255);
	else
		draw_logo(target, 255);
	return target;
}

// from and to mixed, to at level from 0 to 255. Xenon's VMX has no integer multiplies (vmuleub stops a title with
// 0xC000001D), so the mix is eight averages, one for each of the level's bits from the lowest: averaging with to where
// the bit is set and with from where it isn't leaves from + (to - from) * level / 256 in each byte, give or take the
// averages' rounding. 255 gives to itself, so the fade ends on the splash exactly.
static void draw_blend(volatile uint32_t *pixels, uint32_t level)
{
	enum { LEVEL_BITS = 8 };
	const uint32_t bytes = xsdk_gpu_resolve_bytes(SPLASH_WIDTH, SPLASH_HEIGHT);
	if (level >= 255) {
		memcpy((void *)(uintptr_t)pixels, splash.to, bytes);
		__asm__ volatile("sync" ::: "memory");
		return;
	}
	vector bool char toward_to[LEVEL_BITS];
	for (uint32_t bit = 0; bit < LEVEL_BITS; bit++) {
		const unsigned char mask = (unsigned char)(0u - (level >> bit & 1));
		toward_to[bit] = (vector bool char)vec_splats(mask);
	}
	const vector unsigned char *const from = (const vector unsigned char *)splash.from;
	const vector unsigned char *const to = (const vector unsigned char *)splash.to;
	vector unsigned char *const out = (vector unsigned char *)(uintptr_t)pixels;
	for (uint32_t i = 0; i < bytes / VECTOR_BYTES; i++) {
		const vector unsigned char a = from[i];
		const vector unsigned char b = to[i];
		vector unsigned char mixed = a;
		for (uint32_t bit = 0; bit < LEVEL_BITS; bit++)
			mixed = vec_avg(mixed, vec_sel(a, b, toward_to[bit]));
		out[i] = mixed;
	}
	__asm__ volatile("sync" ::: "memory");
}

static void free_fade_frames(void)
{
	free(splash.from);
	free(splash.to);
	splash.from = NULL;
	splash.to = NULL;
}

static uint32_t elapsed_ms(const struct timespec *start)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000);
}

// Draws each step into the buffer not on screen, ending on the logo, or the title's image, at full brightness: from
// black, or from the frame on screen before. A whole image, or a whole mixed frame, takes longer to draw than the
// logo's coloured runs, so its steps follow the clock: fewer of them, the fade as long.
static NTSTATUS fade_in(void)
{
	struct timespec start;
	(void)clock_gettime(CLOCK_MONOTONIC, &start);
	for (uint32_t frame = 0;; frame++) {
		const uint32_t elapsed = splash.pixels || splash.from ? elapsed_ms(&start) : frame * FRAME_MS;
		const uint32_t level = elapsed >= FADE_MS ? 255 : elapsed * 255 / FADE_MS;
		volatile uint32_t *const buffer = splash.buffers[frame % BUFFERS];
		if (splash.from)
			draw_blend(buffer, level);
		else if (splash.pixels)
			draw_image(buffer, level);
		else
			draw_logo(buffer, level);
		const NTSTATUS status = xsdk_display_show(xsdk_gpu_address(buffer), SPLASH_WIDTH);
		splash.shown = frame % BUFFERS;
		if (!NT_SUCCESS(status) || elapsed >= FADE_MS)
			return status;
		(void)xsdk_thread_sleep(FRAME_MS);
	}
}

// XAM shows its notifications ("Player1 signed in") only in a frame the title hands VdSwap: it draws the frame and the
// notification into a surface of its own, which is to show instead (docs/HARDWARE.md, "The Guide shows through
// VdSwap"). So after the fade, while the title has released the GPU (xsdk_gpu_release), the splash's buffer goes
// through VdSwap each frame, and XAM's surface shows while VdSwap gives one back. Once the title takes the GPU again,
// its own buffer is back on screen.
static void run_frames(void)
{
	volatile uint32_t *const buffer = splash.buffers[splash.shown];
	const uint32_t address = xsdk_gpu_address(buffer);
	DisplaySize own;
	const bool sized = xsdk_display_plan(SPLASH_WIDTH, SPLASH_HEIGHT, SPLASH_WIDTH, &own);
	bool showing_system = false;
	while (!splash.stop) {
		(void)xsdk_thread_sleep(FRAME_MS);
		GpuSurface system;
		uint32_t fence = 0;
		const bool swapped = xsdk_gpu_shared_swap(buffer, SPLASH_WIDTH, SPLASH_HEIGHT, &system, &fence);
		// Shown once the GPU is done with it: outside the lock, which the title would otherwise wait on.
		if (swapped)
			(void)xsdk_gpu_wait(fence, FRAME_FENCE_TIMEOUT_MS);
		DisplaySize size;
		if (swapped && system.width && sized && xsdk_display_plan(system.width, system.height, system.pitch, &size)) {
			(void)xsdk_display_show_sized(system.address, &size);
			showing_system = true;
		} else if (showing_system) {
			(void)xsdk_display_show_sized(address, &own);
			showing_system = false;
		}
	}
	// The first frame flips only the address where the display isn't letterboxed: the splash's scale is to be up.
	if (showing_system)
		(void)xsdk_display_show_sized(address, &own);
}

static void *fade_thread(void *unused)
{
	(void)unused;
	// Off the hardware thread that started it, which goes on with the title start.
	(void)xsdk_thread_move(FADE_HARDWARE_THREAD);
	splash.faded = fade_in();
	free_fade_frames();
	if (NT_SUCCESS(splash.faded))
		run_frames();
	return NULL;
}

// Ends the fade and the frames after it, and gives the GPU back to the title; the fade's status, or STATUS_SUCCESS
// with none running.
static NTSTATUS wait_for_fade(void)
{
	if (!splash.fading)
		return STATUS_SUCCESS;
	splash.stop = true;
	(void)pthread_join(splash.fader, NULL);
	xsdk_gpu_share(false);
	splash.fading = false;
	free(splash.copy);
	splash.copy = NULL;
	splash.pixels = NULL;
	if (!NT_SUCCESS(splash.faded))
		xsdk_log_write("splash: the fade failed: 0x%08X", (unsigned)splash.faded);
	return splash.faded;
}

static void free_buffers(void)
{
	for (uint32_t i = 0; i < BUFFERS; i++) {
		if (splash.buffers[i])
			xsdk_gpu_free(splash.buffers[i]);
	}
	free_fade_frames();
	splash = (Splash){ .up = false };
}

NTSTATUS xsdk_splash_begin(void)
{
	if (splash.up)
		return STATUS_SUCCESS;
	uint32_t width = 0;
	uint32_t height = 0;
	NTSTATUS status = xsdk_display_open(XSDK_DISPLAY_720P, &width, &height);
	if (NT_SUCCESS(status) && (width != SPLASH_WIDTH || height != SPLASH_HEIGHT)) {
		xsdk_display_close();
		status = STATUS_NOT_SUPPORTED;
	}
	if (!NT_SUCCESS(status))
		return status;
	const uint32_t bytes = xsdk_gpu_resolve_bytes(SPLASH_WIDTH, SPLASH_HEIGHT);
	splash = (Splash){ .buffers = { xsdk_gpu_alloc(bytes), xsdk_gpu_alloc(bytes) }, .up = true };
	status = splash.buffers[0] && splash.buffers[1] ? STATUS_SUCCESS : STATUS_NO_MEMORY;
	if (NT_SUCCESS(status)) {
		fill_black(splash.buffers[0]);
		fill_black(splash.buffers[1]);
		const size_t image_bytes = (size_t)image.width * image.height * sizeof *image.pixels;
		splash.width = image.width;
		splash.height = image.height;
		splash.copy = image.pixels ? malloc(image_bytes) : NULL;
		if (splash.copy)
			memcpy(splash.copy, image.pixels, image_bytes);
		splash.pixels = splash.copy;
		// The frame on screen, where the CPU can read it, and the splash to mix it into: read before the splash
		// shows a buffer of its own, after which the system may free the frame.
		splash.from = capture_opened_on();
		if (splash.from) {
			const uint32_t *const kept = splash.pixels;
			splash.pixels = image.pixels;
			splash.to = draw_target();
			splash.pixels = kept;
			if (!splash.to)
				free_fade_frames();
		}
		// XAM draws its notifications over the splash's frames by what it's told of the display.
		xsdk_display_describe(SPLASH_WIDTH, SPLASH_HEIGHT);
		xsdk_gpu_share(true);
		// Without a copy of the title's image (or a thread), the fade runs here, from the title's pixels.
		if ((splash.copy || !image.pixels) && pthread_create(&splash.fader, NULL, fade_thread, NULL) == 0) {
			splash.fading = true;
			// The caller is between GPU calls; its next takes the GPU back.
			xsdk_gpu_release();
		} else {
			xsdk_gpu_share(false);
			free(splash.copy);
			splash.copy = NULL;
			splash.pixels = image.pixels;
			status = fade_in();
			free_fade_frames();
			splash.pixels = NULL;
		}
	}
	if (!NT_SUCCESS(status)) {
		xsdk_display_close();
		free_buffers();
		xsdk_log_write("splash: failed: 0x%08X", (unsigned)status);
	}
	return status;
}

void xsdk_splash_end(void)
{
	if (!splash.up || splash.handed_over)
		return;
	(void)wait_for_fade();
	xsdk_display_close();
	free_buffers();
}

bool xsdk_splash_hand_over(XsdkDisplayMode mode, uint32_t *width, uint32_t *height)
{
	if (!splash.up || splash.handed_over)
		return false;
	// The fade goes on: nothing flips until the title's first frame, which waits for it (xsdk_splash_settle); so do the
	// splash's frames, so XAM's notifications go on showing while the title starts, at 1920x1080 too:
	// xsdk_present_open tells XAM of the title's front buffers only once the frames stop. Not for a letterboxed
	// display, which XAM is told of as 1280x960 with the bars, as the splash's frames aren't.
	// A title that set a mode of its own while the splash showed gets a display of its own in it.
	if (xsdk_display_mode_changed()) {
		xsdk_log_write("splash: the mode changed since it opened; the title's display opens for the new one");
		xsdk_splash_end();
		return false;
	}
	splash.handed_over = true;
	xsdk_display_mode_size(mode, width, height);
	if (xsdk_display_letterboxed())
		splash.stop = true;
	return true;
}

void xsdk_splash_settle(void)
{
	if (splash.up)
		(void)wait_for_fade();
}

void xsdk_splash_free(void)
{
	assert(splash.handed_over);
	(void)wait_for_fade();
	free_buffers();
}

NTSTATUS xsdk_splash_show(uint32_t duration_ms)
{
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status))
		return status;
	status = xsdk_splash_begin();
	if (NT_SUCCESS(status)) {
		// The fade runs meanwhile, on its own thread: duration_ms counts from its start.
		for (uint32_t shown_ms = 0; shown_ms < duration_ms; shown_ms += FRAME_MS)
			(void)xsdk_thread_sleep(FRAME_MS);
		xsdk_splash_end();
	}
	const NTSTATUS closed = xsdk_gpu_close();
	return NT_SUCCESS(status) ? closed : status;
}
