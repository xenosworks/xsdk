#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

// Sets the console's output mode from the XEX's own name, so a run on a devkit can change the mode with no one at the
// screen: probe_set_mode_1280x720p.xex, probe_set_mode_1920x1080i.xex, probe_set_mode_640x480p_n.xex (_n for 4:3,
// widescreen otherwise). It sets what the Display settings set for the cable now connected: the cable's resolution
// (user setting 0x13 HDMI, 0x14 component, 0x15 VGA, width high and height low, -1080 for 1080p), the timing (two bits
// a cable in user setting 0x2B), the widescreen flag (user setting 0x0A, 0x10000), then the mode itself through
// VdSetDisplayModeOverride and VdSetDisplayMode, as Silverdash360's display.set does.

uint32_t HalGetCurrentAVPack(void);
NTSTATUS ExSetXConfigSetting(uint16_t category, uint16_t setting, const void *buffer, uint16_t buffer_bytes);
NTSTATUS ExReadModifyWriteXConfigSettingUlong(uint16_t category, uint16_t setting, uint32_t and_mask, uint32_t or_mask);
uint32_t VdSetDisplayModeOverride(uint32_t width, uint32_t height, float refresh, uint32_t scan, const void *options);

enum {
	USER = 3,
	VIDEO_FLAGS = 0x0A,
	HDMI_SIZE = 0x13,
	COMPONENT_SIZE = 0x14,
	VGA_SIZE = 0x15,
	TIMINGS = 0x2B,
	WIDESCREEN = 0x10000,
	LETTERBOX = 0x100000,
	TIMINGS_TRIED = 4,
};

static uint16_t size_setting(uint32_t pack)
{
	switch (pack) {
	case 4:
	case 8:
		return HDMI_SIZE;
	case 6:
		return VGA_SIZE;
	case 0:
	case 3:
		return COMPONENT_SIZE;
	default:
		return 0;
	}
}

// 576-line modes run at 50 Hz, every other at 60 (59.94).
static float refresh_for(uint32_t height)
{
	return height == 576 ? 50.0f : 59.94f;
}

static bool override(uint32_t width, uint32_t height, bool interlaced, uint32_t timing)
{
	uint8_t options[16] = { 0 };
	options[3] = 0x10;
	options[0x0C] = (uint8_t)timing;
	return VdSetDisplayModeOverride(width, height, refresh_for(height), interlaced ? 1 : 2, options) != 0;
}

static void log_mode(const char *when)
{
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write("set_mode: %s: %ux%u%s, widescreen %u, %.3f Hz, standard %u", when, (unsigned)mode.display_width,
		(unsigned)mode.display_height, mode.is_interlaced ? "i" : "p", (unsigned)mode.is_widescreen,
		(double)mode.refresh_rate, (unsigned)mode.video_standard);
}

int main(void)
{
	const char *name = ExLoadedImageName ? strrchr(ExLoadedImageName, '\\') : NULL;
	unsigned width = 0;
	unsigned height = 0;
	char scan = 0;
	char rest[8] = "";
	if (!name || sscanf(name, "\\probe_set_mode_%ux%u%c%7[^.]", &width, &height, &scan, rest) < 3 ||
		(scan != 'i' && scan != 'p')) {
		xsdk_log_write("set_mode: FAILED: no mode in the name %s", ExLoadedImageName ? ExLoadedImageName : "(none)");
		return 1;
	}
	const bool interlaced = scan == 'i';
	const bool wide = strcmp(rest, "_n") != 0;
	const uint32_t pack = HalGetCurrentAVPack() & 0xFF;
	log_mode("before");
	int timing = -1;
	for (uint32_t t = 0; t < TIMINGS_TRIED && override(width, height, interlaced, t); t++) {
		VIDEO_MODE mode;
		VdQueryVideoMode(&mode);
		const float wanted = refresh_for(height);
		if (mode.refresh_rate > wanted - 1.0f && mode.refresh_rate < wanted + 1.0f) {
			timing = (int)t;
			break;
		}
	}
	if (timing < 0) {
		(void)VdSetDisplayModeOverride(0, 0, 0.0f, 0, NULL);
		xsdk_log_write("set_mode: FAILED: the kernel has no %s Hz timing for %ux%u%c on AV pack %u",
			height == 576 ? "50" : "60", width, height, scan, (unsigned)pack);
		return 1;
	}
	const uint16_t setting = size_setting(pack);
	NTSTATUS size_status = 0;
	NTSTATUS timing_status = 0;
	if (setting) {
		const int16_t stored = height == 1080 && !interlaced ? -1080 : (int16_t)height;
		const uint32_t size = (uint32_t)width << 16 | (uint16_t)stored;
		size_status = ExSetXConfigSetting(USER, setting, &size, sizeof size);
		const uint32_t shift = 2 * (pack == 8 ? 4 : pack);
		timing_status = ExReadModifyWriteXConfigSettingUlong(USER, TIMINGS, ~(3u << shift), (uint32_t)timing << shift);
	}
	const NTSTATUS flags_status = ExReadModifyWriteXConfigSettingUlong(
		USER, VIDEO_FLAGS, ~(uint32_t)(WIDESCREEN | LETTERBOX), wide ? WIDESCREEN : 0);
	(void)VdSetDisplayModeOverride(0, 0, 0.0f, 0, NULL);
	log_mode("the settings alone");
	(void) override(width, height, interlaced, (uint32_t)timing);
	const uint32_t result = VdSetDisplayMode(0);
	(void)xsdk_thread_sleep(1000);
	log_mode("after");
	xsdk_log_write(
		"set_mode: %ux%u%c %s on AV pack %u: timing %d, size 0x%08X, timings 0x%08X, flags 0x%08X, "
		"VdSetDisplayMode 0x%08X",
		width, height, scan, wide ? "widescreen" : "4:3", (unsigned)pack, timing, (unsigned)size_status,
		(unsigned)timing_status, (unsigned)flags_status, (unsigned)result);
	return 0;
}
