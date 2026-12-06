#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "bar_scene.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/thread.h"

// XAM's UI runs over a presenting title, unattended: the moving bar, the keyboard opened by the title itself, and XAM
// building its UI's frames while it shows. XAM's threads run only in the kernel's system slices, which the display's
// line interrupt starts; a viewport that never reaches that line froze XAM's UI (docs/HARDWARE.md, "XAM's time comes at
// a line of the display"). No one need press anything: the title ends itself through XAM with the keyboard still
// open, as leaving through Xbox Home does, since a title that ends on its own with XAM's UI open hangs
// (docs/HARDWARE.md, "The Guide, milestone 37"). XAM can end it only while XAM runs: where these checks fail the title
// presents on and the console is to be rebooted. On the console only; Xenia has no system slices.

enum {
	BUFFERS = 3,
	SWAP_INTERVAL = 1,
	BAR_ARGB = 0xFF00FFFF,
	// The Guide's first opening held a frame up 2.7 s while XAM loaded it (docs/HARDWARE.md).
	BEGIN_TIMEOUT_MS = 5000,
	OPEN_FRAME = 120,
	// XAM's UI gets a second to come up, then is watched for five.
	SETTLE_MS = 1000,
	WATCH_MS = 5000,
	// XAM gave a new command buffer 642 times over 1,058 frames of the Guide; frozen, 4 or 5 times in all.
	MIN_COMMAND_CHANGES = 20,
	KEYBOARD_CHARS = 32,
	// The processors' control regions, 4 KB apart from 0x80240000, each with its ready mask at 0x164; outside a system
	// slice it leaves out XAM's priorities (kernel 2.0.17559.0, 0x8009e5f0; docs/HARDWARE.md).
	PCR_BASE = 0x80240000,
	PCR_STRIDE = 0x1000,
	PCR_READY_MASK = 0x164,
	TITLE_MASK = 0xF6DBFC03,
	// The kernel gives system slices on hardware threads 2 to 5; the sampler watches the first.
	SYSTEM_THREAD = 2,
	SAMPLER_THREAD = 1,
};

static uint32_t passed_count;
static uint32_t failed_count;
static XAM_OVERLAPPED overlapped;
static uint16_t typed[KEYBOARD_CHARS];
static const uint16_t title[] = u"ui_check";
static const uint16_t description[] = u"XAM's UI over a presenting title; it closes by itself.";
static volatile bool sampling;
static volatile bool sampler_done;
static volatile uint32_t samples;
static volatile uint32_t system_samples;

static void check(const char *name, bool passed)
{
	xsdk_log_write("%s: %s", passed ? "PASS" : "FAIL", name);
	passed_count += passed;
	failed_count += !passed;
}

static uint32_t elapsed_ms(const struct timespec *start)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000);
}

// Counts the samples in which the watched processor was in a system slice, a millisecond apart.
static uint32_t sampler(void *context)
{
	(void)context;
	volatile const uint32_t *const mask =
		(volatile const uint32_t *)(uintptr_t)(PCR_BASE + SYSTEM_THREAD * PCR_STRIDE + PCR_READY_MASK);
	while (!sampler_done) {
		if (sampling) {
			samples = samples + 1;
			system_samples = system_samples + (*mask != TITLE_MASK);
		}
		(void)xsdk_thread_sleep(1);
	}
	return 0;
}

int main(void)
{
	xsdk_log_write("ui_check: the title opens the keyboard at frame %u and ends itself", (unsigned)OPEN_FRAME);
	HANDLE thread;
	const bool sampler_started = NT_SUCCESS(xsdk_thread_create_on(&thread, 0, sampler, NULL, SAMPLER_THREAD));
	if (sampler_started)
		(void)NtClose(thread);
	BarScene scene;
	uint32_t width = 0;
	uint32_t height = 0;
	const bool presenting = sampler_started && NT_SUCCESS(xsdk_gpu_open()) && bar_scene_open(&scene, BAR_ARGB) &&
		NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height));
	check("ui: GPU, scene, present and sampler", presenting);
	if (!presenting)
		return 1;

	uint32_t result = 0;
	uint32_t changes_at_watch = 0;
	XsdkGpuStats gpu;
	struct timespec opened;
	bool kept_up = true;
	for (uint32_t frame = 0;; frame++) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
			kept_up = false;
			break;
		}
		bar_scene_draw(&scene, frame, address);
		xsdk_present_end();
		if (frame == OPEN_FRAME) {
			result = XamShowKeyboardUI(0, 0, title, title, description, typed, KEYBOARD_CHARS, &overlapped);
			(void)clock_gettime(CLOCK_MONOTONIC, &opened);
			xsdk_log_write("ui: XamShowKeyboardUI 0x%08X", (unsigned)result);
			if (result != ERROR_IO_PENDING)
				break;
		}
		if (frame <= OPEN_FRAME)
			continue;
		const uint32_t ms = elapsed_ms(&opened);
		if (!sampling && ms >= SETTLE_MS) {
			xsdk_gpu_stats(&gpu);
			changes_at_watch = gpu.system_changes;
			sampling = true;
		}
		if (ms >= SETTLE_MS + WATCH_MS)
			break;
	}
	sampling = false;
	xsdk_gpu_stats(&gpu);
	const uint32_t changes = gpu.system_changes - changes_at_watch;
	XsdkPresentStats present;
	xsdk_present_stats(&present);
	xsdk_log_write(
		"ui: over %u ms XAM drew %u frames, its surface showed %u, its commands changed %u times; hardware "
		"thread %u in a system slice in %u of %u samples",
		(unsigned)WATCH_MS, (unsigned)gpu.system_draws, (unsigned)present.system_frames, (unsigned)changes,
		(unsigned)SYSTEM_THREAD, (unsigned)system_samples, (unsigned)samples);
	check("ui: every frame queued in time", kept_up);
	check("ui: the keyboard opened", result == ERROR_IO_PENDING);
	check("ui: XAM's surface showed in the title's frames' place", present.system_frames > 0);
	check("ui: XAM built its UI's frames", changes >= MIN_COMMAND_CHANGES);
	check("ui: the system had its time while XAM's UI showed", system_samples > 0);
	xsdk_log_write("ui_check: %u passed, %u failed", (unsigned)passed_count, (unsigned)failed_count);
	// XAM ends the title as it does from Xbox Home, while the title still presents.
	xsdk_log_write("ui_check: XAM ends the title, which goes back to the dashboard");
	sampler_done = true;
	XamLoaderTerminateTitle();
	for (uint32_t frame = 0;; frame++) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS)))
			break;
		bar_scene_draw(&scene, frame, address);
		xsdk_present_end();
	}
	return failed_count != 0;
}
