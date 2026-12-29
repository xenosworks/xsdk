#include <stdbool.h>
#include <stdint.h>

#include "bar_scene.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/thread.h"

// Why XAM's UI froze over xsdk titles (docs/HARDWARE.md, "XAM's time comes at a line of the display"): the moving bar,
// the keyboard opened by the title after 3 s, so no one need press anything, a canary thread on each hardware thread
// counting up a sleep at a time, and a sampler noting each processor's running thread, whether it's in a system slice
// and the display's line registers. Everything is read back with XBDM getmem from probe_state, as the title runs on.

enum {
	BUFFERS = 3,
	SWAP_INTERVAL = 1,
	BAR_ARGB = 0xFF00FFFF,
	BEGIN_TIMEOUT_MS = 5000,
	OPEN_FRAME = 180,
	KEYBOARD_CHARS = 64,
	SLOTS = 6,
	SAMPLES = 4000,
	// The processor control regions, 4 KB apart, each with its running thread at 0x100 (kernel 0x8009b140).
	PCR_BASE = 0x80240000,
	PCR_STRIDE = 0x1000,
	PCR_CURRENT_THREAD = 0x100,
	PCR_READY_MASK = 0x164,
	TITLE_MASK = 0xF6DBFC03,
	D1MODE_V_COUNTER = 0x194C,
	DISPLAY_STATUS = 0x1951,
	LINE_INTERRUPT = 0x10000,
};

static volatile uint32_t *const registers = (volatile uint32_t *)0x7FC80000;

typedef struct {
	uint32_t magic;
	uint32_t frame;
	uint32_t keyboard_result;
	uint32_t keyboard_frame;
	uint32_t timeouts;
	uint32_t canary_thread[XSDK_HARDWARE_THREADS];
	uint32_t canary_pcr[XSDK_HARDWARE_THREADS];
	uint32_t canary_kthread[XSDK_HARDWARE_THREADS];
	volatile uint32_t canary[XSDK_HARDWARE_THREADS];
	// Per processor, the kernel threads found running there, before the keyboard opened ([0]) and after ([1]).
	uint32_t samples[2];
	uint32_t seen[2][XSDK_HARDWARE_THREADS][SLOTS][2];
	// The display interrupt registers 0x194C to 0x1951 at each phase, and the samples in which processor 2 to 5 had
	// the scheduler mask that lets system threads run (kernel 0x8009e6c8).
	uint32_t display[2][6];
	uint32_t system_mask[2][XSDK_HARDWARE_THREADS];
	uint32_t line_status[2];
} ProbeState;

volatile ProbeState probe_state = { .magic = 0x55495354 };

static XAM_OVERLAPPED overlapped;
static uint16_t typed[KEYBOARD_CHARS];
static const uint16_t title[] = { 0x70, 0x72, 0x6F, 0x62, 0x65, 0 };

static uint32_t canary(void *context)
{
	const uint32_t index = (uint32_t)(uintptr_t)context;
	probe_state.canary_thread[index] = xsdk_thread_hardware_thread();
	uint32_t pcr;
	__asm__ volatile("mr %0, 13" : "=r"(pcr));
	probe_state.canary_pcr[index] = pcr;
	probe_state.canary_kthread[index] = *(volatile uint32_t *)(uintptr_t)(pcr + 0x100);
	for (;;) {
		probe_state.canary[index] = probe_state.canary[index] + 1;
		(void)xsdk_thread_sleep(1);
	}
	return 0;
}

static void note(uint32_t phase, uint32_t processor, uint32_t thread)
{
	volatile uint32_t (*slots)[2] = probe_state.seen[phase][processor];
	for (uint32_t i = 0; i < SLOTS; i++) {
		if (slots[i][1] && slots[i][0] == thread) {
			slots[i][1]++;
			return;
		}
		if (!slots[i][1]) {
			slots[i][0] = thread;
			slots[i][1] = 1;
			return;
		}
	}
}

static uint32_t sampler(void *context)
{
	(void)context;
	for (;;) {
		const uint32_t phase = probe_state.keyboard_frame && probe_state.frame > probe_state.keyboard_frame + 120 ? 1
			: probe_state.frame > 60 && !probe_state.keyboard_frame                                               ? 0
																												  : 2;
		if (phase < 2 && probe_state.samples[phase] < SAMPLES) {
			for (uint32_t p = 0; p < XSDK_HARDWARE_THREADS; p++) {
				const uint32_t pcr = PCR_BASE + p * PCR_STRIDE;
				note(phase, p, *(volatile uint32_t *)(uintptr_t)(pcr + PCR_CURRENT_THREAD));
				probe_state.system_mask[phase][p] +=
					*(volatile uint32_t *)(uintptr_t)(pcr + PCR_READY_MASK) != TITLE_MASK;
			}
			if (!probe_state.samples[phase])
				for (uint32_t r = 0; r < 6; r++)
					probe_state.display[phase][r] = registers[D1MODE_V_COUNTER + r];
			probe_state.line_status[phase] += (registers[DISPLAY_STATUS] & LINE_INTERRUPT) != 0;
			probe_state.samples[phase]++;
		}
		(void)xsdk_thread_sleep(1);
	}
	return 0;
}

int main(void)
{
	xsdk_log_write("probe_ui_starve: the keyboard opens at frame %u", (unsigned)OPEN_FRAME);
	for (uint32_t i = 0; i < XSDK_HARDWARE_THREADS; i++) {
		HANDLE thread;
		if (NT_SUCCESS(xsdk_thread_create_on(&thread, 0, canary, (void *)(uintptr_t)i, i)))
			(void)NtClose(thread);
	}
	HANDLE sampling;
	if (NT_SUCCESS(xsdk_thread_create_on(&sampling, 0, sampler, NULL, 1)))
		(void)NtClose(sampling);
	BarScene scene;
	uint32_t width = 0;
	uint32_t height = 0;
	if (!NT_SUCCESS(xsdk_gpu_open()) || !bar_scene_open(&scene, BAR_ARGB) ||
		!NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height))) {
		xsdk_log_write("probe_ui_starve: no GPU");
		return 1;
	}
	for (uint32_t frame = 0;; frame++) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
			probe_state.timeouts++;
			continue;
		}
		bar_scene_draw(&scene, frame, address);
		xsdk_present_end();
		probe_state.frame = frame;
		if (frame == OPEN_FRAME) {
			probe_state.keyboard_result =
				XamShowKeyboardUI(0, 0, title, title, title, typed, KEYBOARD_CHARS, &overlapped);
			probe_state.keyboard_frame = frame;
			xsdk_log_write("probe_ui_starve: XamShowKeyboardUI 0x%08X", (unsigned)probe_state.keyboard_result);
		}
	}
	return 0;
}
