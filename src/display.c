#include "xsdk/display.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "gpu_private.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

// Display registers by index: libxenon's names (libxenon:drivers/xenos/xenos.h:11-54), else Xenia's style.
enum {
	UNKNOWN_0A10 = 0x0A10,
	UNKNOWN_0A11 = 0x0A11,
	// The output's window inside the CRTC's active area: 60, 60, 0 and 0 where VdGetCurrentDisplayInformation gave a
	// window overscan of 0, 60, 0 and 60 and a 640x360 scaled size on a 640x480 output, all 0 at 1080p; the scaler's
	// output has to fit the window, or no vblank comes (docs/HARDWARE.md, "The picture off-centre at 480p"). libxenon
	// writes them 0 (libxenon:drivers/xenos/xenos.c), and names them D1CRTC_MVP_*.
	UNKNOWN_1811 = 0x1811,
	UNKNOWN_1812 = 0x1812,
	UNKNOWN_1813 = 0x1813,
	UNKNOWN_1814 = 0x1814,
	D1CRTC_DOUBLE_BUFFER_CONTROL = 0x183B,
	D1GRPH_PRIMARY_SURFACE_ADDRESS = 0x1844,
	D1GRPH_PITCH = 0x1848,
	D1GRPH_X_END = 0x184D,
	D1GRPH_Y_END = 0x184E,
	DC_LUT_RW_MODE = 0x1921,
	DC_LUT_RW_INDEX = 0x1922,
	// The colour written at DC_LUT_RW_INDEX, 10 bits a channel, the index counting up after each (XAM's writes as the
	// Guide fades in; docs/HARDWARE.md).
	DC_LUT_30_COLOR = 0x1925,
	DC_LUT_WRITE_EN_MASK = 0x1927,
	DC_LUT_AUTOFILL = 0x1928,
	DC_LUTA_CONTROL = 0x1930,
	// Bit 0 interleaves an interlaced output's two fields from the surface's lines; the kernel sets it on an interlaced
	// mode with its scaler off and writes 0 with the scaler on (VdpInitializePrimarySurface, VdInitializeScaler;
	// kernel 2.0.17559.0), as the scaler makes the fields itself (xf86-video-radeonhd:src/rhd_regs.h,
	// D1MODE_DATA_FORMAT at 0x6528; docs/HARDWARE.md, "Composite 480i and 576i").
	D1MODE_DATA_FORMAT = 0x194A,
	// The line being scanned, in viewport lines (xenia:src/xenia/gpu/graphics_system.cc:189-192; docs/HARDWARE.md).
	R500_D1MODE_V_COUNTER = 0x194C,
	// The line, in viewport lines, whose interrupt gives XAM and the system their time on hardware threads 2 to 5,
	// start and end (xf86-video-radeonhd:src/rhd_regs.h, D1MODE_VLINE_START_END at 0x6538; docs/HARDWARE.md, "XAM's
	// time comes at a line of the display").
	D1MODE_VLINE_START_END = 0x194E,
	// Where in the surface the viewport starts, x high: D3D leaves 160 here for 960x720 of a 1280x720 surface on a
	// 4:3 output (docs/HARDWARE.md, "The picture off-centre at 480p").
	AVIVO_D1MODE_VIEWPORT_START = 0x1960,
	AVIVO_D1MODE_VIEWPORT_SIZE = 0x1961,
	AVIVO_D1SCL_SCALER_ENABLE = 0x1964,
	AVIVO_D1SCL_SCALER_TAP_CONTROL = 0x1965,
	// Filter control, scale factor and start phase, horizontal then vertical (docs/HARDWARE.md).
	UNKNOWN_196C = 0x196C,
	UNKNOWN_196D = 0x196D,
	UNKNOWN_196E = 0x196E,
	UNKNOWN_1970 = 0x1970,
	UNKNOWN_1971 = 0x1971,
	UNKNOWN_1972 = 0x1972,
	AVIVO_D1SCL_UPDATE = 0x1973,
	// The vertical start phase of an interlaced output's bottom field (xenon-emu:XenosRegisters.h:935,
	// D1SCL_VERT_FILTER_INIT_BOT); the system's scaler writes it a scale step past the top field's (docs/HARDWARE.md,
	// "XAM's UI on interlaced outputs").
	UNKNOWN_1977 = 0x1977,
	// The viewport's width over 4, less one (libxenon:drivers/xenos/xenos.c:390, 397).
	UNKNOWN_197A = 0x197A,
	// Bit 0 follows VdSetDisplayMode's 0x40000000 flag (VdSetDisplayMode; debug kernel 2.0.17489.0, 0x800f77c4).
	UNKNOWN_1E4E = 0x1E4E,
};

enum {
	APPLY_TIMEOUT_MS = 100,
	// Reads of 0x60EC a flip from the vblank callback allows before going on.
	FLIP_POLLS = 1000,
	AUTOFILL_TIMEOUT_MS = 100,
	AUTOFILL_DONE = 2,
	LUT_ALL_CHANNELS = 7,
	LUT_ENTRIES = 256,
	WIDTH_720P = 1280,
	HEIGHT_720P = 720,
	WIDTH_1080P = 1920,
	HEIGHT_1080P = 1080,
	SCALE_ONE_LOG2 = 24,
	// 2 taps each way through the built-in filter, the only setting that scaled whole (docs/HARDWARE.md).
	TWO_TAPS = 0x101,
	TAPS = 2,
	BUILT_IN_FILTER = 0x100,
	// The highest vertical scale an interlaced output takes is below this, in 8.24 (plan_area); the scaler keeps steps
	// of 0x20 (docs/HARDWARE.md).
	INTERLACED_SCALE_LIMIT = 2u << 24,
	SCALE_STEP = 0x20,
	// Holds the scaler's registers until it's released (xf86-video-radeonhd:src/rhd_regs.h:412-413).
	SCALER_UPDATE_LOCK = 0x10000,
	// D1MODE_DATA_FORMAT's interleave bit.
	INTERLEAVE_FIELDS = 1,
	// Three frames at 60 Hz.
	SCALER_TAKE_TIMEOUT_US = 50000,
	// The smallest source the kernel's scaler setup takes; a smaller one stops the console (VdpInternalScalerSetup).
	KERNEL_SCALER_MIN_WIDTH = 320,
	KERNEL_SCALER_MIN_HEIGHT = 200,
	MICROSECONDS_PER_SECOND = 1000000,
};

typedef struct {
	uint32_t address;
	uint32_t pitch;
	uint32_t x_end;
	uint32_t y_end;
} Surface;

enum {
	SCALER_ENABLE,
	SCALER_TAP_CONTROL,
	VIEWPORT_SIZE,
	VIEWPORT_WIDTH_QUARTER,
	HORIZONTAL_FILTER,
	HORIZONTAL_SCALE,
	HORIZONTAL_PHASE,
	VERTICAL_FILTER,
	VERTICAL_SCALE,
	VERTICAL_PHASE,
	VIEWPORT_START,
	WINDOW_1811,
	WINDOW_1812,
	WINDOW_1813,
	WINDOW_1814,
	VERTICAL_PHASE_BOTTOM,
	SCALER_REGISTERS,
};

_Static_assert((int)SCALER_REGISTERS == (int)DISPLAY_SCALER_REGISTERS, "DisplaySize holds the scaler's registers");

// The registers the scaling probes wrote and put back, which gave the display back to XAM, and the viewport's start and
// the output's window, which a title or the system before may have left elsewhere (docs/HARDWARE.md).
static const uint32_t scaler_registers[SCALER_REGISTERS] = { AVIVO_D1SCL_SCALER_ENABLE, AVIVO_D1SCL_SCALER_TAP_CONTROL,
	AVIVO_D1MODE_VIEWPORT_SIZE, UNKNOWN_197A, UNKNOWN_196C, UNKNOWN_196D, UNKNOWN_196E, UNKNOWN_1970, UNKNOWN_1971,
	UNKNOWN_1972, AVIVO_D1MODE_VIEWPORT_START, UNKNOWN_1811, UNKNOWN_1812, UNKNOWN_1813, UNKNOWN_1814, UNKNOWN_1977 };

static bool is_open;
// Whether this title has had the kernel set the output to its mode (take_kernel_mode).
static bool mode_taken;
// The kernel's mode as the display last opened, for xsdk_display_mode_changed.
static VIDEO_MODE opened_mode;
static uint32_t mode_width;
static uint32_t mode_height;
static Surface old_surface;
// Set while the title's front buffer is 1280x720 on the SDK's scaling rather than the kernel's.
static bool scaling;
// Set on the kernel's mode where other surfaces can be planned onto the kernel's output: XAM's, while the Guide shows.
static bool kernel_planned;
// Whether the output is interlaced, where the scaler starts each field on a phase of its own.
static bool interlaced;
// Set where the screen is 4:3, or the title forced it, for xsdk_present to letterbox its frames.
static bool letterboxed;
static bool letterbox_forced;
static bool scaler_applied;
static uint32_t old_scaler[SCALER_REGISTERS];
// The kernel's line for the system's time, and the viewport height it was placed in.
static uint32_t old_vline;
static uint32_t old_data_format;
static uint32_t old_vline_height;
static uint32_t new_scaler[SCALER_REGISTERS];
// The scaler as the kernel's setup last left it, filter tables loaded for it, while the display is open: written again
// from the vblank interrupt, where the kernel can't be called, when the same picture comes back after the Guide.
static bool kernel_scaler_valid;
static uint32_t kernel_scaler[SCALER_REGISTERS];
// The output the scaler fills, while scaling.
static uint32_t output_width;
static uint32_t output_height;
// The output lines a 16:9 picture takes, while scaling: output_height, or fewer where letterboxed.
static uint32_t area_lines;
// The size of the surface shown, while scaling: the front buffer's, or XAM's while the Guide shows.
static DisplaySize shown_size;

// Whether the LUT holds the ramp: from the first surface of the title's own, until the display closes.
static bool lut_filled;

// libxenon's autofill of a linear ramp; the screen stays black without it (libxenon:drivers/xenos/xenos.c:419-424).
static NTSTATUS fill_lut(void)
{
	gpu_registers[DC_LUTA_CONTROL] = 0;
	gpu_registers[DC_LUT_RW_INDEX] = 0;
	gpu_registers[DC_LUT_RW_MODE] = 0;
	gpu_registers[DC_LUT_WRITE_EN_MASK] = LUT_ALL_CHANNELS;
	gpu_registers[DC_LUT_AUTOFILL] = 1;
	for (uint32_t waited_ms = 0; !(gpu_registers[DC_LUT_AUTOFILL] & AUTOFILL_DONE); waited_ms++) {
		if (waited_ms == AUTOFILL_TIMEOUT_MS)
			return STATUS_IO_TIMEOUT;
		(void)xsdk_thread_sleep(1);
	}
	return STATUS_SUCCESS;
}

// Black in every entry, as XAM leaves the LUT for a title's start: the surface shown then, at address 0, holds whatever
// that memory does, and shows as static once the LUT is filled (docs/HARDWARE.md, "Static at a title's start and
// end"). A D3D title's start loads its own ramp.
static void blank_lut(void)
{
	gpu_registers[DC_LUT_RW_MODE] = 0;
	gpu_registers[DC_LUT_RW_INDEX] = 0;
	gpu_registers[DC_LUT_WRITE_EN_MASK] = LUT_ALL_CHANNELS;
	for (uint32_t i = 0; i < LUT_ENTRIES; i++)
		gpu_registers[DC_LUT_30_COLOR] = 0;
}

// The ramp, once the display shows a surface of the title's own; never while the surface from before is up.
static NTSTATUS fill_lut_once(NTSTATUS shown)
{
	if (!NT_SUCCESS(shown) || lut_filled)
		return shown;
	const NTSTATUS status = fill_lut();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("display: the LUT autofill didn't finish: 0x%08X", (unsigned)status);
		return status;
	}
	lut_filled = true;
	return STATUS_SUCCESS;
}

// Source over output in 8.24 (docs/HARDWARE.md, "Scaling 1280x720 by hand").
static uint32_t scale(uint32_t source, uint32_t output)
{
	return (uint32_t)(((uint64_t)source << SCALE_ONE_LOG2) / output);
}

// (scale + taps + 1) / 2 in 16.16 (docs/HARDWARE.md, "What AMD's code says about the scaler").
static uint32_t phase(uint32_t scale_8_24)
{
	return ((TAPS + 1) << 15) + (scale_8_24 >> 9);
}

// The bottom field's start, a scale step past the top's: (3 * scale + taps + 1) / 2, as the system's scaler places it
// (docs/HARDWARE.md, "XAM's UI on interlaced outputs").
static uint32_t bottom_phase(uint32_t scale_8_24)
{
	return phase(scale_8_24) + (scale_8_24 >> 8);
}

// The scaler filling the output with width by height, or showing it 1:1 with the scaler off as libxenon does
// (xenos.c:381-417): the viewport from the surface's top left, the window the whole output. On the kernel's mode, its
// own front buffer keeps the kernel's scaler as it was, and another surface fills the kernel's window.
// On the SDK's scaling, area_height lines in the middle of the output take the surface, the window holding the rest
// above and below as the kernel's own letterboxing does at 480p (docs/HARDWARE.md, "Letterboxing in the output's
// window").
static void plan_area(uint32_t width, uint32_t height, uint32_t area_height, uint32_t *values)
{
	if (!scaling && width == mode_width && height == mode_height) {
		memcpy(values, old_scaler, sizeof old_scaler);
		return;
	}
	const uint32_t horizontal = scale(width, output_width);
	uint32_t vertical = scale(height, area_height);
	// On an interlaced output a vertical scale of 2, each field's step 4 source lines, stopped the display at 480i, the
	// line counter held at its first lines; a step under it ran (docs/HARDWARE.md, "Composite 480i and 576i"). 1280x720
	// letterboxed into 360 lines is the only plan that reaches 2.
	if (interlaced && vertical >= INTERLACED_SCALE_LIMIT)
		vertical = INTERLACED_SCALE_LIMIT - SCALE_STEP;
	// On an interlaced output the scaler stays on, at 1:1 too, so the fields stay the scaler's to make (write_scaler);
	// XAM's 640x480 surface shown with it off at 480i, the fields not interleaved, stopped the display
	// (docs/HARDWARE.md, "Composite 480i and 576i").
	values[SCALER_ENABLE] = interlaced || horizontal != 1u << SCALE_ONE_LOG2 || vertical != 1u << SCALE_ONE_LOG2;
	values[SCALER_TAP_CONTROL] = TWO_TAPS;
	values[VIEWPORT_SIZE] = width << 16 | height;
	values[VIEWPORT_WIDTH_QUARTER] = width / 4 - 1;
	values[HORIZONTAL_FILTER] = old_scaler[HORIZONTAL_FILTER] | BUILT_IN_FILTER;
	values[HORIZONTAL_SCALE] = horizontal;
	values[HORIZONTAL_PHASE] = phase(horizontal);
	values[VERTICAL_FILTER] = old_scaler[VERTICAL_FILTER] | BUILT_IN_FILTER;
	values[VERTICAL_SCALE] = vertical;
	values[VERTICAL_PHASE] = phase(vertical);
	values[VIEWPORT_START] = 0;
	// Top, bottom, left and right, as the kernel's scaler builder orders them (docs/HARDWARE.md).
	const uint32_t above = (output_height - area_height) / 2;
	values[WINDOW_1811] = scaling ? above : old_scaler[WINDOW_1811];
	values[WINDOW_1812] = scaling ? output_height - area_height - above : old_scaler[WINDOW_1812];
	values[WINDOW_1813] = scaling ? 0 : old_scaler[WINDOW_1813];
	values[WINDOW_1814] = scaling ? 0 : old_scaler[WINDOW_1814];
	values[VERTICAL_PHASE_BOTTOM] = interlaced ? bottom_phase(vertical) : old_scaler[VERTICAL_PHASE_BOTTOM];
}

static void plan_values(uint32_t width, uint32_t height, uint32_t *values)
{
	plan_area(width, height, output_height, values);
}

// The lines a 16:9 picture takes on the output, from area_lines.
static uint32_t letterbox_lines(void)
{
	return area_lines;
}

// Whether a size is a TV's, its screen 16:9 or 4:3 as the widescreen setting says, its pixels any shape (720x480 is
// both); any other is a monitor's, its pixels square, its screen the size's shape (1280x1024 is 5:4, 1440x900 16:10).
static bool tv_size(uint32_t width, uint32_t height)
{
	return (height == 480 || height == 576) ? width <= 720
											: (width == 1280 && height == 720) || (width == 1920 && height == 1080);
}

// The lines of the output a picture of this shape takes, across its width, on an even line; all of them where it's
// at least as wide, or the bars would be under 1% of the lines (1366x768, 1360x768).
static uint32_t lines_at(const VIDEO_MODE *video, uint32_t screen_across, uint32_t screen_down)
{
	const uint32_t height = video->display_height;
	const uint32_t lines = (uint32_t)((uint64_t)height * screen_across * 9 / ((uint64_t)screen_down * 16));
	return lines * 100 >= height * 99 ? height : lines & ~1u;
}

// The lines of the output a 16:9 picture takes: every line of a 16:9 screen; on a narrower one, as many as its width
// gives at 16:9, the rest bars above and below (360 of 480 on 4:3, 810 of 900 on 16:10, 720 of 1024 on 5:4). Forced, no
// more than on a 4:3 screen.
static uint32_t picture_lines(const VIDEO_MODE *video, bool forced)
{
	const bool tv = tv_size(video->display_width, video->display_height);
	uint32_t lines = tv ? lines_at(video, video->is_widescreen ? 16 : 4, video->is_widescreen ? 9 : 3)
						: lines_at(video, video->display_width, video->display_height);
	const uint32_t boxed = lines_at(video, 4, 3);
	return forced && boxed < lines ? boxed : lines;
}

// The output's mode: its own size where VdQueryVideoMode gives 1280x720 for it (1440x900, 1680x1050);
// VdQueryVideoMode's where the real one has no size.
static void query_mode(VIDEO_MODE *video)
{
	memset(video, 0, sizeof *video);
	VdQueryRealVideoMode(video);
	if (!video->display_width || !video->display_height) {
		memset(video, 0, sizeof *video);
		VdQueryVideoMode(video);
	}
}

// The front buffer a scaling mode gives on the output planned: 1920x1080 for the 1080p mode on a progressive 1920x1080
// widescreen output, not letterboxed; 1280x720 otherwise.
static void size_on(XsdkDisplayMode mode, const VIDEO_MODE *video, bool letterbox, uint32_t *width, uint32_t *height)
{
	const bool full = mode == XSDK_DISPLAY_1080P && !letterbox && !video->is_interlaced &&
		video->display_width == WIDTH_1080P && video->display_height == HEIGHT_1080P;
	*width = full ? WIDTH_1080P : WIDTH_720P;
	*height = full ? HEIGHT_1080P : HEIGHT_720P;
}

static void size_for(XsdkDisplayMode mode, uint32_t *width, uint32_t *height)
{
	size_on(mode, &opened_mode, letterboxed, width, height);
}

// Whether the SDK scales its front buffer to this output, any the kernel reports a size for; otherwise the kernel's
// mode.
static bool scales_to(const VIDEO_MODE *video)
{
	return video->display_width && video->display_height;
}

// The kernel works out its mode from the settings and a title's mode override, and forgets the override when a title
// ends; it leaves the output in the mode it was set to, for the next title to set again. D3D's device does at its start
// (VdSetDisplayMode, as XAM's VideoModeInitialize calls it). Without that, a title after one that set a mode of its own
// (576p at 50 Hz on HDMI, say) found the output there and the kernel reporting 1080p at 60 Hz, opened its display for
// that, and no vblank came (docs/HARDWARE.md, "The output keeps a title's mode"). Once a title, before the display is
// first read; 0x40000000 as the output has it now, which D3D sets and xsdk's displays have run without.
static void take_kernel_mode(void)
{
	if (mode_taken || !gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE])
		return;
	mode_taken = true;
	const uint32_t flags = gpu_registers[UNKNOWN_1E4E] & 1 ? 0x40000000 : 0;
	const uint32_t viewport = gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE];
	const uint32_t result = VdSetDisplayMode(flags);
	if (gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE] != viewport)
		xsdk_log_write("display: the output was in another mode (viewport %ux%u), now the kernel's (%ux%u); 0x%08X",
			(unsigned)(viewport >> 16), (unsigned)(viewport & 0xFFFF),
			(unsigned)(gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE] >> 16),
			(unsigned)(gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE] & 0xFFFF), (unsigned)result);
}

enum {
	SCAN_INTERLACED = 1,
	SCAN_PROGRESSIVE = 2,
};

NTSTATUS xsdk_display_set_mode(uint32_t width, uint32_t height, float refresh_hz, bool interlaced)
{
	if (is_open)
		return STATUS_INVALID_DEVICE_STATE;
	// As the output has it: 0x40000000 as D3D passes it set 0x1E4E's bit 0, and the screen went black
	// (docs/HARDWARE.md).
	const uint32_t flags = gpu_registers[UNKNOWN_1E4E] & 1 ? 0x40000000 : 0;
	static const uint8_t options[16];
	const bool current = width == XSDK_DISPLAY_MODE_CURRENT;
	const bool cleared = !current && (!width || !height);
	uint32_t taken = 1;
	if (cleared)
		(void)VdSetDisplayModeOverride(0, 0, 0.0f, 0, NULL);
	else if (!current)
		taken = VdSetDisplayModeOverride(
			width, height, refresh_hz, interlaced ? SCAN_INTERLACED : SCAN_PROGRESSIVE, options);
	if (!taken) {
		xsdk_log_write("display: the kernel didn't take %ux%u%s at %u.%02u Hz", (unsigned)width, (unsigned)height,
			interlaced ? "i" : "p", (unsigned)refresh_hz, (unsigned)(refresh_hz * 100.0f) % 100);
		return STATUS_NOT_SUPPORTED;
	}
	(void)VdSetDisplayMode(flags);
	// The output is in the kernel's mode now: take_kernel_mode has nothing more to do for this title.
	mode_taken = true;
	VIDEO_MODE now;
	query_mode(&now);
	xsdk_log_write("display: the output set to %ux%u%s at %u.%02u Hz%s", (unsigned)now.display_width,
		(unsigned)now.display_height, now.is_interlaced ? "i" : "p", (unsigned)now.refresh_rate,
		(unsigned)(now.refresh_rate * 100.0f) % 100,
		cleared       ? ", the settings' mode"
			: current ? ", the settings' and the title's override"
					  : "");
	return STATUS_SUCCESS;
}

static bool same_mode(const VIDEO_MODE *a, const VIDEO_MODE *b)
{
	return a->display_width == b->display_width && a->display_height == b->display_height &&
		a->is_interlaced == b->is_interlaced && a->is_widescreen == b->is_widescreen &&
		a->refresh_rate == b->refresh_rate;
}

bool xsdk_display_mode_changed(void)
{
	assert(is_open);
	VIDEO_MODE now;
	query_mode(&now);
	return !same_mode(&now, &opened_mode);
}

void xsdk_display_planned_size(XsdkDisplayMode mode, uint32_t *width, uint32_t *height)
{
	take_kernel_mode();
	const uint32_t viewport = gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE];
	VIDEO_MODE video;
	query_mode(&video);
	if (!viewport) {
		*width = *height = 0;
	} else if (mode == XSDK_DISPLAY_KERNEL || !scales_to(&video)) {
		*width = viewport >> 16;
		*height = viewport & 0xFFFF;
	} else {
		size_on(mode, &video, picture_lines(&video, letterbox_forced) < video.display_height, width, height);
	}
}

void xsdk_display_mode_size(XsdkDisplayMode mode, uint32_t *width, uint32_t *height)
{
	assert(is_open);
	// A splash on the kernel's mode, its front buffer 1280x720 there (at 1080i), hands over at that size.
	if (!scaling) {
		*width = mode_width;
		*height = mode_height;
		return;
	}
	size_for(mode, width, height);
}

// The scaler's registers and the system's line as the display opens, to plan from and to put back at close.
static void save_scaler(void)
{
	for (uint32_t i = 0; i < SCALER_REGISTERS; i++)
		old_scaler[i] = gpu_registers[scaler_registers[i]];
	old_vline = gpu_registers[D1MODE_VLINE_START_END];
	old_data_format = gpu_registers[D1MODE_DATA_FORMAT];
	old_vline_height = old_scaler[VIEWPORT_SIZE] & 0xFFFF;
}

// The output the kernel's scaler fills, size times its scale's inverse: the kernel's window inside the CRTC's active
// area, 1920x1080 at 1080i (docs/HARDWARE.md, "XAM's UI on interlaced outputs").
static uint32_t scaled_size(uint32_t size, uint32_t scale_8_24)
{
	if (!old_scaler[SCALER_ENABLE] || !scale_8_24)
		return size;
	return (uint32_t)((((uint64_t)size << SCALE_ONE_LOG2) + scale_8_24 / 2) / scale_8_24);
}

// On the kernel's mode, its front buffer stays on the kernel's scaler, and XAM's surface is planned onto the same
// output while the Guide shows: without it, the Guide never showed on interlaced outputs (docs/HARDWARE.md).
static void plan_kernel(uint32_t viewport)
{
	save_scaler();
	letterboxed = false;
	output_width = scaled_size(viewport >> 16, old_scaler[HORIZONTAL_SCALE]);
	output_height = scaled_size(viewport & 0xFFFF, old_scaler[VERTICAL_SCALE]);
	kernel_planned = output_width && output_height;
	xsdk_log_write("display: the kernel's %ux%u on a %ux%u output%s", (unsigned)(viewport >> 16),
		(unsigned)(viewport & 0xFFFF), (unsigned)output_width, (unsigned)output_height,
		interlaced ? ", interlaced" : "");
}

// Plans the mode's front buffer on the output: across its width, and down the lines a 16:9 picture takes there.
static bool plan_scaler(XsdkDisplayMode mode)
{
	const VIDEO_MODE video = opened_mode;
	if (!scales_to(&video)) {
		xsdk_log_write("display: the output is %ux%u, interlaced %u, which xsdk doesn't scale to; the kernel's mode",
			(unsigned)video.display_width, (unsigned)video.display_height, (unsigned)video.is_interlaced);
		return false;
	}
	save_scaler();
	output_width = video.display_width;
	output_height = video.display_height;
	area_lines = picture_lines(&video, letterbox_forced);
	letterboxed = area_lines < output_height;
	size_for(mode, &mode_width, &mode_height);
	// What xsdk_display_show shows the mode's surface with, the splash and present's frames: at its shape on a screen
	// narrower than 16:9.
	plan_area(mode_width, mode_height, letterboxed ? letterbox_lines() : output_height, new_scaler);
	xsdk_log_write("display: %ux%u %s to the %ux%u%s output", (unsigned)mode_width, (unsigned)mode_height,
		new_scaler[SCALER_ENABLE] ? "scaled" : "shown 1:1", (unsigned)video.display_width,
		(unsigned)video.display_height, video.is_interlaced ? " interlaced" : "");
	if (letterboxed)
		xsdk_log_write("display: xsdk_present letterboxes its frames into %u lines, as %s", (unsigned)area_lines,
			letterbox_forced ? "the title asks" : "the screen is narrower than 16:9");
	return true;
}

void xsdk_display_force_letterbox(bool force)
{
	letterbox_forced = force;
}

bool xsdk_display_letterboxed(void)
{
	assert(is_open);
	return scaling && letterboxed;
}

bool xsdk_display_output(uint32_t *width, uint32_t *height)
{
	assert(is_open);
	*width = output_width;
	*height = output_height;
	return scaling || kernel_planned;
}

bool xsdk_display_plan(uint32_t width, uint32_t height, uint32_t pitch, DisplaySize *size)
{
	assert(is_open);
	if (!scaling && !kernel_planned)
		return false;
	size->pitch = pitch;
	size->width = width;
	size->height = height;
	plan_values(width, height, size->scaler);
	return true;
}

void xsdk_display_mode_plan(uint32_t pitch, DisplaySize *size)
{
	assert(is_open);
	*size = (DisplaySize){ .pitch = pitch, .width = mode_width, .height = mode_height };
	// On the kernel's mode, the kernel's scaler as it was.
	if (scaling)
		memcpy(size->scaler, new_scaler, sizeof size->scaler);
	else
		plan_values(mode_width, mode_height, size->scaler);
}

// What D3D tells XAM about the title's display, 64 bytes, which XAM draws the frame under the Guide by: the front
// buffer's size and the output's, then the scaler between them, the front buffer's corners, the output's size and the
// filters, 0 for the defaults (docs/HARDWARE.md, "The Guide shows through VdSwap").
typedef struct {
	uint16_t front_width;
	uint16_t front_height;
	uint16_t output_width;
	uint16_t output_height;
	uint32_t left;
	uint32_t top;
	uint32_t right;
	uint32_t bottom;
	uint32_t scaled_width;
	uint32_t scaled_height;
	uint32_t filters[8];
} DisplayDescription;

_Static_assert(sizeof(DisplayDescription) == 64, "XAM copies 64 bytes");

enum {
	// VdCallGraphicsNotificationRoutines's event for a DisplayDescription.
	EVENT_DISPLAY = 1,
};

// The kernel's record of the display (VdGetCurrentDisplayInformation), which the kernel writes with its scaler alone.
// XAM places its notifications by it, over the title's frames: a point of its own surface goes to the same part of the
// record's source rectangle, and the popup is sized by the record's scale. Left as the system had it, 1280x720 scaled
// to a 1920x1080 output or 640x480 to 1280x720, the popups of a title whose frames are the output's size kept to the
// top left of the screen, the bottom right corner's in the middle (docs/HARDWARE.md, "XAM places its notifications by
// the kernel's record").
static DISPLAY_INFO old_record;
static bool same_picture(const uint32_t *a, const uint32_t *b);
// The picture the record holds while the display is open, where xsdk or the kernel's setup for xsdk wrote it.
static bool record_valid;
static uint32_t recorded[SCALER_REGISTERS];
// Set where the record was written for the display's own end (xsdk_display_unscale_changed): close leaves it.
static bool record_final;

enum {
	// The filter D3D passes where nothing is scaled; 0 has the kernel choose.
	UNSCALED_FILTER = 7,
	KERNEL_FILTER = 0,
};

// Writes the record alone: VdInitializeScaler would set the scaler too, and asserts a mode the kernel hasn't got once
// the display's modes were read again. This one writes commands, which nothing runs, from a plan that holds nothing.
static bool write_record(uint32_t source_xy, uint32_t source_wh, uint32_t output_xy, uint32_t output_wh,
	uint32_t front_wh, uint32_t vertical_type, const D3DFILTER_PARAMETERS *vertical, uint32_t horizontal_type,
	const D3DFILTER_PARAMETERS *horizontal)
{
	enum { PLAN_BYTES = 0x580, COMMAND_DWORDS = 256 };
	static const uint32_t plan[PLAN_BYTES / sizeof(uint32_t)];
	static uint32_t commands[COMMAND_DWORDS];
	// A smaller source stops the console in the kernel's setup.
	if (source_wh >> 16 < KERNEL_SCALER_MIN_WIDTH || (source_wh & 0xFFFF) < KERNEL_SCALER_MIN_HEIGHT ||
		!(output_wh >> 16) || !(output_wh & 0xFFFF))
		return false;
	return VdInitializeScalerCommandBuffer(source_xy, source_wh, output_xy, output_wh, front_wh, vertical_type,
			   vertical, horizontal_type, horizontal, plan, commands, COMMAND_DWORDS) != 0;
}

// Records a plan's picture of a width by height front buffer, where the record doesn't hold it already. Not from the
// vblank interrupt.
static void record_plan(uint32_t width, uint32_t height, const uint32_t *values)
{
	if (record_final || (record_valid && same_picture(values, recorded)))
		return;
	const uint32_t top = values[WINDOW_1811];
	const uint32_t bottom = values[WINDOW_1812];
	const uint32_t left = values[WINDOW_1813];
	const uint32_t right = values[WINDOW_1814];
	if (output_width <= left + right || output_height <= top + bottom)
		return;
	static const D3DFILTER_PARAMETERS no_settings;
	const uint32_t source = values[VIEWPORT_SIZE];
	const uint32_t output = (output_width - left - right) << 16 | (output_height - top - bottom);
	const uint32_t filter = values[SCALER_ENABLE] ? KERNEL_FILTER : UNSCALED_FILTER;
	if (!write_record(values[VIEWPORT_START], source, left << 16 | top, output, width << 16 | height, filter,
			&no_settings, filter, &no_settings)) {
		xsdk_log_write("display: the kernel didn't record %ux%u on %ux%u", (unsigned)(source >> 16),
			(unsigned)(source & 0xFFFF), (unsigned)(output >> 16), (unsigned)(output & 0xFFFF));
		return;
	}
	memcpy(recorded, values, sizeof recorded);
	record_valid = true;
	xsdk_log_write("display: the kernel's record now %ux%u on %ux%u", (unsigned)(source >> 16),
		(unsigned)(source & 0xFFFF), (unsigned)(output >> 16), (unsigned)(output & 0xFFFF));
}

// The record as the display opened, for the system's own surface once the display is its again.
static void restore_record(void)
{
	if (!record_valid || record_final)
		return;
	const uint32_t *p = old_record.scaler_parameters;
	const uint32_t front = (uint32_t)old_record.front_buffer_width << 16 | old_record.front_buffer_height;
	// No rectangle is the whole front buffer.
	const bool whole = !p[2] || !p[3];
	const uint32_t source_xy = whole ? 0 : p[0] << 16 | p[1];
	const uint32_t source_wh = whole ? front : (p[2] - p[0]) << 16 | (p[3] - p[1]);
	const uint32_t output_xy =
		(uint32_t)old_record.display_window_overscan[0] << 16 | old_record.display_window_overscan[1];
	D3DFILTER_PARAMETERS vertical;
	D3DFILTER_PARAMETERS horizontal;
	memcpy(&vertical, &p[7], sizeof vertical);
	memcpy(&horizontal, &p[11], sizeof horizontal);
	const bool restored =
		write_record(source_xy, source_wh, output_xy, p[4] << 16 | p[5], front, p[6], &vertical, p[10], &horizontal);
	DISPLAY_INFO now;
	memset(&now, 0, sizeof now);
	VdGetCurrentDisplayInformation(&now);
	if (!restored || memcmp(&now, &old_record, sizeof now))
		xsdk_log_write("display: the kernel's record is %ux%u on %ux%u, not as before (%ux%u on %ux%u)%s",
			(unsigned)now.front_buffer_width, (unsigned)now.front_buffer_height, (unsigned)now.scaler_parameters[4],
			(unsigned)now.scaler_parameters[5], (unsigned)old_record.front_buffer_width,
			(unsigned)old_record.front_buffer_height, (unsigned)p[4], (unsigned)p[5],
			restored ? "" : ": the kernel refused it");
	if (memcmp(&now, &old_record, sizeof now)) {
		const uint32_t *a = (const uint32_t *)&now;
		const uint32_t *b = (const uint32_t *)&old_record;
		for (uint32_t i = 0; i < sizeof now / 4; i++)
			if (a[i] != b[i])
				xsdk_log_write(
					"display: record word %u is %08X, was %08X", (unsigned)i, (unsigned)a[i], (unsigned)b[i]);
	}
	record_valid = false;
}

// Without it XAM keeps whatever display it was told of before, and draws that much of the frame: 640x480 of 1280x720
// on the console.
// What VdQueryVideoMode, which XAM scales by, gave as XAM was last told of the display.
static VIDEO_MODE described_mode;

void xsdk_display_describe(uint32_t width, uint32_t height)
{
	uint32_t output_width = 0;
	uint32_t output_height = 0;
	if (!xsdk_display_output(&output_width, &output_height))
		return;
	// Letterboxed, the mode's surface is scaled to the lines in the window.
	const bool boxed = scaling && letterboxed && width == mode_width && height == mode_height;
	const DisplayDescription description = {
		.front_width = (uint16_t)width,
		.front_height = (uint16_t)height,
		.output_width = (uint16_t)output_width,
		.output_height = (uint16_t)output_height,
		.right = width,
		.bottom = height,
		.scaled_width = output_width,
		.scaled_height = boxed ? letterbox_lines() : output_height,
	};
	memset(&described_mode, 0, sizeof described_mode);
	VdQueryVideoMode(&described_mode);
	VdCallGraphicsNotificationRoutines(EVENT_DISPLAY, &description);
	// The record for the same frames: the kernel's setup writes it only where xsdk has it scale them.
	if (!scaling)
		return;
	uint32_t values[SCALER_REGISTERS];
	if (width == mode_width && height == mode_height)
		memcpy(values, new_scaler, sizeof values);
	else
		plan_values(width, height, values);
	record_plan(width, height, values);
}

bool xsdk_display_unscale_changed(uint32_t width, uint32_t height)
{
	VIDEO_MODE now;
	memset(&now, 0, sizeof now);
	VdQueryVideoMode(&now);
	const uint32_t shown_width = described_mode.display_width;
	const uint32_t shown_height = described_mode.display_height;
	if (!shown_width || !now.display_width || (shown_width >= width && shown_height >= height) ||
		(now.display_width == shown_width && now.display_height == shown_height &&
			now.is_interlaced == described_mode.is_interlaced))
		return false;
	// XAM goes by the kernel's record of the display from here (write_record).
	static const D3DFILTER_PARAMETERS no_filter;
	const uint32_t size = shown_width << 16 | shown_height;
	if (!write_record(0, size, 0, size, size, UNSCALED_FILTER, &no_filter, UNSCALED_FILTER, &no_filter))
		return false;
	record_final = true;
	return true;
}

NTSTATUS xsdk_display_open(XsdkDisplayMode mode, uint32_t *width, uint32_t *height)
{
	assert(!is_open);
	take_kernel_mode();
	// The output's own mode, 1440x900 where VdQueryVideoMode gives 1280x720.
	query_mode(&opened_mode);
	// The size the display scales up, width high (xenia:src/xenia/gpu/graphics_system.cc:191-194; docs/HARDWARE.md).
	const uint32_t viewport = gpu_registers[AVIVO_D1MODE_VIEWPORT_SIZE];
	if (!viewport) {
		xsdk_log_write("display: no display controller");
		return STATUS_NOT_SUPPORTED;
	}
	// Not yet: the LUT is filled with the first surface of the title's own (fill_lut_once).
	lut_filled = false;
	old_surface = (Surface){
		.address = gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS],
		.pitch = gpu_registers[D1GRPH_PITCH],
		.x_end = gpu_registers[D1GRPH_X_END],
		.y_end = gpu_registers[D1GRPH_Y_END],
	};
	interlaced = opened_mode.is_interlaced != 0;
	kernel_planned = false;
	kernel_scaler_valid = false;
	memset(&old_record, 0, sizeof old_record);
	VdGetCurrentDisplayInformation(&old_record);
	record_valid = false;
	record_final = false;
	// plan_area plans for the open being made: before the plan, scaling still held the last open's, false at a
	// title's first open and after the kernel's mode, and the plan became the kernel's scaler, with no window.
	scaling = mode != XSDK_DISPLAY_KERNEL;
	scaling = scaling && plan_scaler(mode);
	scaler_applied = false;
	if (!scaling) {
		mode_width = viewport >> 16;
		mode_height = viewport & 0xFFFF;
		plan_kernel(viewport);
	}
	*width = mode_width;
	*height = mode_height;
	is_open = true;
	return STATUS_SUCCESS;
}

// The kernel places the system's line 6% of the viewport before its end, on an even line (kernel 2.0.17559.0,
// 0x80102e80). A viewport shorter than that line never reaches it, and then XAM, its dialogs and the Guide never run;
// so the line keeps its place in a viewport of the given height.
static void place_vline(uint32_t height)
{
	const uint32_t line = old_vline & 0xFFFF;
	if (!old_vline_height || !line)
		return;
	const uint32_t placed = (uint32_t)((uint64_t)line * height / old_vline_height) & ~1u;
	gpu_registers[D1MODE_VLINE_START_END] = (placed + 1) << 16 | placed;
}

// Whether two plans show the same part of a surface in the same part of the output.
static bool same_picture(const uint32_t *a, const uint32_t *b)
{
	static const uint32_t placing[] = { SCALER_ENABLE, VIEWPORT_SIZE, VIEWPORT_START, WINDOW_1811, WINDOW_1812,
		WINDOW_1813, WINDOW_1814 };
	for (uint32_t i = 0; i < sizeof placing / sizeof placing[0]; i++)
		if (a[placing[i]] != b[placing[i]])
			return false;
	return true;
}

// Has the kernel set the scaler for the plan's picture, as a D3D title's display is set: its filters, taps and phases
// for the scales, and their coefficient tables, which xsdk's own two taps go without. Without them 576i showed a faint
// copy of the picture and 480i 4:3 only a band of it (docs/HARDWARE.md, "480i and 576i on screen, and the kernel's
// scaler setup"). Not from the vblank interrupt: it takes the kernel's locks.
static bool kernel_setup(const uint32_t *values)
{
	const uint32_t top = values[WINDOW_1811];
	const uint32_t bottom = values[WINDOW_1812];
	const uint32_t left = values[WINDOW_1813];
	const uint32_t right = values[WINDOW_1814];
	const uint32_t source = values[VIEWPORT_SIZE];
	if (output_width <= left + right || output_height <= top + bottom || source >> 16 < KERNEL_SCALER_MIN_WIDTH ||
		(source & 0xFFFF) < KERNEL_SCALER_MIN_HEIGHT)
		return false;
	// All 0: the kernel's own settings for each filter it picks.
	static const D3DFILTER_PARAMETERS kernel_filter;
	const uint32_t output = (output_width - left - right) << 16 | (output_height - top - bottom);
	if (!VdInitializeScaler(
			values[VIEWPORT_START], source, left << 16 | top, output, source, 0, &kernel_filter, 0, &kernel_filter)) {
		xsdk_log_write("display: the kernel's scaler setup refused %ux%u to %ux%u; xsdk's own",
			(unsigned)(source >> 16), (unsigned)(source & 0xFFFF), (unsigned)(output >> 16),
			(unsigned)(output & 0xFFFF));
		return false;
	}
	for (uint32_t i = 0; i < SCALER_REGISTERS; i++)
		kernel_scaler[i] = gpu_registers[scaler_registers[i]];
	kernel_scaler_valid = true;
	// The setup records the picture it sets, the output's window with it, which the record written alone doesn't
	// get: set up for the scaler as the display opened, the record is the system's again, for close to leave.
	memcpy(recorded, values, sizeof recorded);
	record_valid = values != old_scaler;
	xsdk_log_write("display: the kernel's scaler setup for %ux%u to %ux%u: taps 0x%03X", (unsigned)(source >> 16),
		(unsigned)(source & 0xFFFF), (unsigned)(output >> 16), (unsigned)(output & 0xFFFF),
		(unsigned)kernel_scaler[SCALER_TAP_CONTROL]);
	return true;
}

// may_call_kernel is false from the vblank interrupt.
static void write_scaler(const uint32_t *values, bool may_call_kernel)
{
	const bool restoring = values == old_scaler;
	// The kernel's setup on the SDK's scaling to a TV's size; a monitor's keeps xsdk's own, as the kernel works its
	// window out from its own mode's size, which isn't the output's there.
	const bool kernel_plan = scaling && !restoring && values[SCALER_ENABLE] && tv_size(output_width, output_height);
	if (kernel_plan && kernel_scaler_valid && same_picture(values, kernel_scaler))
		values = kernel_scaler;
	else if (kernel_plan && may_call_kernel && kernel_setup(values))
		values = kernel_scaler;
	gpu_registers[AVIVO_D1SCL_UPDATE] = SCALER_UPDATE_LOCK;
	for (uint32_t i = 0; i < SCALER_REGISTERS; i++)
		gpu_registers[scaler_registers[i]] = values[i];
	// An interlaced output with the scaler on and the fields interleaved too, or neither, never reached its vblank:
	// the line counter wrapped short of the viewport's end (docs/HARDWARE.md, "Composite 480i and 576i"). The kernel's
	// setup clears the bit; a progressive output keeps its own.
	if (interlaced)
		gpu_registers[D1MODE_DATA_FORMAT] = restoring ? old_data_format
			: values[SCALER_ENABLE]                   ? old_data_format & ~INTERLEAVE_FIELDS
													  : old_data_format | INTERLEAVE_FIELDS;
	else if (values == kernel_scaler)
		gpu_registers[D1MODE_DATA_FORMAT] = old_data_format;
	gpu_registers[AVIVO_D1SCL_UPDATE] = 0;
	// The kernel's setup moves the line too.
	place_vline(values[VIEWPORT_SIZE] & 0xFFFF);
}

// XAM writes both 0x2840 and D1GRPH, then sets 0x60EC, which the display clears (docs/HARDWARE.md).
static NTSTATUS apply(const Surface *surface)
{
	gpu_registers[UNKNOWN_0A10] = surface->address;
	gpu_registers[UNKNOWN_0A11] = surface->pitch;
	gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS] = surface->address;
	gpu_registers[D1GRPH_PITCH] = surface->pitch;
	gpu_registers[D1GRPH_X_END] = surface->x_end;
	gpu_registers[D1GRPH_Y_END] = surface->y_end;
	gpu_registers[D1CRTC_DOUBLE_BUFFER_CONTROL] = 1;
	for (uint32_t waited_ms = 0; gpu_registers[D1CRTC_DOUBLE_BUFFER_CONTROL]; waited_ms++) {
		if (waited_ms == APPLY_TIMEOUT_MS) {
			gpu_registers[D1CRTC_DOUBLE_BUFFER_CONTROL] = 0;
			return STATUS_IO_TIMEOUT;
		}
		(void)xsdk_thread_sleep(1);
	}
	gpu_registers[D1CRTC_DOUBLE_BUFFER_CONTROL] = 0;
	return STATUS_SUCCESS;
}

static uint32_t elapsed_us(const struct timespec *start)
{
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - start->tv_sec) * MICROSECONDS_PER_SECOND + (now.tv_nsec - start->tv_nsec) / 1000);
}

// The counter runs in viewport lines, under 500 on the kernel's 480, so passing height shows the new size has taken.
static void wait_for_scaler(uint32_t height)
{
	struct timespec start;
	(void)clock_gettime(CLOCK_MONOTONIC, &start);
	uint32_t waited_us = 0;
	while (gpu_registers[R500_D1MODE_V_COUNTER] < height && waited_us < SCALER_TAKE_TIMEOUT_US)
		waited_us = elapsed_us(&start);
	xsdk_log_write("display: the line counter reached %u after %u us", (unsigned)gpu_registers[R500_D1MODE_V_COUNTER],
		(unsigned)waited_us);
}

// The display takes it at once (docs/HARDWARE.md, "The vblank callback, flips and giving the callback back").
void xsdk_display_flip(uint32_t address)
{
	gpu_registers[UNKNOWN_0A10] = address;
	gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS] = address;
	gpu_registers[D1CRTC_DOUBLE_BUFFER_CONTROL] = 1;
	for (uint32_t i = 0; i < FLIP_POLLS && gpu_registers[D1CRTC_DOUBLE_BUFFER_CONTROL]; i++)
		;
	gpu_registers[D1CRTC_DOUBLE_BUFFER_CONTROL] = 0;
}

NTSTATUS xsdk_display_show(uint32_t address, uint32_t pitch_pixels)
{
	assert(is_open);
	const Surface surface = { .address = address, .pitch = pitch_pixels, .x_end = pitch_pixels, .y_end = mode_height };
	if (!scaling)
		return fill_lut_once(apply(&surface));
	DisplaySize size;
	xsdk_display_mode_plan(pitch_pixels, &size);
	return xsdk_display_show_sized(address, &size);
}

NTSTATUS xsdk_display_show_sized(uint32_t address, const DisplaySize *size)
{
	assert(is_open && (scaling || kernel_planned));
	const Surface surface = { .address = address, .pitch = size->pitch, .x_end = size->pitch, .y_end = size->height };
	// After XAM's surface, the mode's scaling comes back with the buffer.
	if (scaler_applied && memcmp(&shown_size, size, sizeof *size))
		write_scaler(size->scaler, true);
	shown_size = *size;
	if (scaler_applied)
		return fill_lut_once(apply(&surface));
	// Not at open, while XAM's 640x480 surface still shows: the scaler changes with the first 1280x720 surface.
	write_scaler(size->scaler, true);
	scaler_applied = true;
	const NTSTATUS status = apply(&surface);
	// So a vblank callback set next doesn't read the line counter on the old scale (docs/HARDWARE.md).
	wait_for_scaler(size->height);
	return fill_lut_once(status);
}

void xsdk_display_flip_sized(uint32_t address, const DisplaySize *size)
{
	if (memcmp(&shown_size, size, sizeof *size)) {
		write_scaler(size->scaler, false);
		scaler_applied = true;
		gpu_registers[UNKNOWN_0A11] = size->pitch;
		gpu_registers[D1GRPH_PITCH] = size->pitch;
		gpu_registers[D1GRPH_X_END] = size->pitch;
		gpu_registers[D1GRPH_Y_END] = size->height;
		shown_size = *size;
	}
	xsdk_display_flip(address);
}

void xsdk_display_opened_on(uint32_t *address, uint32_t *pitch, uint32_t *height)
{
	assert(is_open);
	*address = old_surface.address;
	*pitch = old_surface.pitch;
	*height = old_surface.y_end;
}

uint32_t xsdk_display_shown_address(void)
{
	return gpu_registers[D1GRPH_PRIMARY_SURFACE_ADDRESS];
}

void xsdk_display_close(void)
{
	if (!is_open)
		return;
	if (scaler_applied) {
		// The kernel's tables back for the system's own scaling, then its registers as they were.
		if (kernel_scaler_valid && old_scaler[SCALER_ENABLE])
			(void)kernel_setup(old_scaler);
		write_scaler(old_scaler, false);
		gpu_registers[D1MODE_VLINE_START_END] = old_vline;
	}
	kernel_scaler_valid = false;
	restore_record();
	// Black before the surface from before is back, as XAM gave the LUT at the start.
	if (lut_filled)
		blank_lut();
	lut_filled = false;
	(void)apply(&old_surface);
	is_open = false;
}
