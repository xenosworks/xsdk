// XAM's notifications over the splash: the splash's frames go through VdSwap while the title has released the GPU, and
// XAM draws a notification queued meanwhile into them; while the title holds the GPU none goes through, and the
// notification waits for the next release. Each stretch is held long enough to see on the TV or to screenshot over
// XBDM (docs/HARDWARE.md, "XAM's notifications over the splash"). Then the present takes the splash over, at 1920x1080
// where the output is 1080p, and the splash's frames go on until the title's first frame.
#include <stdbool.h>
#include <stdint.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/splash.h"
#include "xsdk/thread.h"

enum {
	// Past the half-second fade.
	FADE_WAIT_MS = 1000,
	// XAM's notification shows for a few seconds.
	HOLD_MS = 6000,
	// After the first frame: long enough for the splash's frames, every 20 ms, to show if they went on.
	AFTER_FIRST_FRAME_MS = 500,
	NOTIFY_TYPE = 14,
	ANY_USER = 0xFF,
	HIGH_PRIORITY = 2,
};

static unsigned passed_count;
static unsigned failed_count;

static void check(const char *name, bool passed)
{
	xsdk_log_write("%s: %s", passed ? "PASS" : "FAIL", name);
	passed_count += passed;
	failed_count += !passed;
}

static XsdkGpuStats stats(void)
{
	XsdkGpuStats now;
	xsdk_gpu_stats(&now);
	return now;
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

int main(void)
{
	xsdk_log_write("splash_check: XAM's notifications over the splash's frames");
	check("GPU open", NT_SUCCESS(xsdk_gpu_open()));
	check("splash up", NT_SUCCESS(xsdk_splash_begin()));
	(void)xsdk_thread_sleep(FADE_WAIT_MS);

	// Released by begin: the splash swaps, and XAM draws the notification into its frames.
	XsdkGpuStats before = stats();
	notify("xsdk splash: a notification over its frames");
	xsdk_log_write("splash_check: released, a notification queued");
	(void)xsdk_thread_sleep(HOLD_MS);
	XsdkGpuStats after = stats();
	xsdk_log_write("splash_check: %u swaps, %u with XAM's drawing", (unsigned)(after.swaps - before.swaps),
		(unsigned)(after.system_draws - before.system_draws));
	check("released, the splash swaps its frames", after.swaps - before.swaps > HOLD_MS / 40);
	check("XAM draws the notification into them", after.system_draws > before.system_draws);

	// The title's GPU call takes the GPU back: no frames, and a notification queued now waits.
	(void)xsdk_gpu_wait(xsdk_gpu_fence(), 1000);
	before = stats();
	notify("xsdk splash: queued while the title holds the GPU");
	xsdk_log_write("splash_check: held by the title, a notification queued");
	(void)xsdk_thread_sleep(HOLD_MS);
	after = stats();
	xsdk_log_write("splash_check: %u swaps, %u with XAM's drawing", (unsigned)(after.swaps - before.swaps),
		(unsigned)(after.system_draws - before.system_draws));
	check("held, the splash swaps nothing", after.swaps == before.swaps && after.system_draws == before.system_draws);

	// Released again: the waiting notification shows.
	before = stats();
	xsdk_gpu_release();
	xsdk_log_write("splash_check: released again");
	(void)xsdk_thread_sleep(HOLD_MS);
	after = stats();
	xsdk_log_write("splash_check: %u swaps, %u with XAM's drawing", (unsigned)(after.swaps - before.swaps),
		(unsigned)(after.system_draws - before.system_draws));
	check("released again, the waiting notification shows", after.system_draws > before.system_draws);

	// Taken over by the present, at 1920x1080 where the output is 1080p: the splash's frames go on until the title's
	// first frame, and XAM draws a notification into them meanwhile, as a title's start can take seconds.
	uint32_t width = 0;
	uint32_t height = 0;
	const bool opened = NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_1080P, 2, 1, &width, &height));
	check("the present takes the splash over", opened);
	if (opened) {
		xsdk_log_write("splash_check: the present open at %ux%u", (unsigned)width, (unsigned)height);
		before = stats();
		xsdk_gpu_release();
		notify("xsdk splash: taken over, before the first frame");
		xsdk_log_write("splash_check: taken over and released, a notification queued");
		(void)xsdk_thread_sleep(HOLD_MS);
		after = stats();
		xsdk_log_write("splash_check: %u swaps, %u with XAM's drawing", (unsigned)(after.swaps - before.swaps),
			(unsigned)(after.system_draws - before.system_draws));
		check("taken over, the splash still swaps its frames", after.swaps - before.swaps > HOLD_MS / 40);
		check("XAM draws the notification into them", after.system_draws > before.system_draws);

		// The first frame (black, as the front buffers start) ends the splash's frames.
		uint32_t address = 0;
		check("the first frame begins", NT_SUCCESS(xsdk_present_begin(&address, 1000)));
		xsdk_present_end();
		before = stats();
		(void)xsdk_thread_sleep(AFTER_FIRST_FRAME_MS);
		after = stats();
		check("after the first frame, the splash swaps nothing", after.swaps == before.swaps);
		xsdk_present_close();
	} else {
		xsdk_splash_end();
	}
	check("GPU close", NT_SUCCESS(xsdk_gpu_close()));
	xsdk_log_write("splash_check: %u passed, %u failed", passed_count, failed_count);
	return failed_count != 0;
}
