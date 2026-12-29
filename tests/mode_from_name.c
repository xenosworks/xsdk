#include "mode_from_name.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

NTSTATUS ExReadModifyWriteXConfigSettingUlong(uint16_t category, uint16_t setting, uint32_t and_mask, uint32_t or_mask);
uint32_t VdSetDisplayModeOverride(uint32_t width, uint32_t height, float refresh, uint32_t scan, const void *options);

enum {
	USER = 3,
	VIDEO_FLAGS = 0x0A,
	WIDESCREEN = 0x10000,
	LETTERBOX = 0x100000,
	SCAN_INTERLACED = 1,
	SCAN_PROGRESSIVE = 2,
};

void test_mode_from_name(void)
{
	const char *path = ExLoadedImageName;
	const char *name = path ? strrchr(path, '\\') : NULL;
	const char *mode_part = name ? strrchr(name, '_') : NULL;
	// The _n of 4:3 is the last part; the mode is the one before it.
	bool wide = true;
	if (mode_part && strncmp(mode_part, "_n.", 3) == 0) {
		wide = false;
		const char *end = mode_part;
		mode_part = NULL;
		for (const char *c = name; c < end; c++)
			if (*c == '_')
				mode_part = c;
	}
	unsigned width = 0;
	unsigned height = 0;
	char scan = 0;
	if (!mode_part || sscanf(mode_part, "_%ux%u%c", &width, &height, &scan) != 3 || (scan != 'i' && scan != 'p'))
		return;
	(void)ExReadModifyWriteXConfigSettingUlong(
		USER, VIDEO_FLAGS, ~(uint32_t)(WIDESCREEN | LETTERBOX), wide ? WIDESCREEN : 0);
	// 576-line modes are the 50 Hz ones.
	const float refresh = height == 576 ? 50.0f : 59.94f;
	uint8_t options[16] = { 0 };
	options[3] = 0x10;
	const uint32_t taken =
		VdSetDisplayModeOverride(width, height, refresh, scan == 'i' ? SCAN_INTERLACED : SCAN_PROGRESSIVE, options);
	const uint32_t result = VdSetDisplayMode(0);
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	xsdk_log_write(
		"mode: asked %ux%u%c%s from the name: override %u, VdSetDisplayMode %08X; now %ux%u%s, widescreen %u, "
		"%.3f Hz",
		width, height, scan, wide ? "" : " 4:3", (unsigned)taken, (unsigned)result, (unsigned)mode.display_width,
		(unsigned)mode.display_height, mode.is_interlaced ? "i" : "p", (unsigned)mode.is_widescreen,
		(double)mode.refresh_rate);
}
