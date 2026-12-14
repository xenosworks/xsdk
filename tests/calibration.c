#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gpu_private.h"
#include "mode_from_name.h"
#include "text_font.h"
#include "tiled_index.h"
#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"

// A calibration picture, presented as a title presents its frames, to see where the display puts the frame (1280x720,
// or the kernel's size where xsdk shows the kernel's mode):
// a 1-pixel white border on the frame's edges, red, green, blue and yellow corner squares at the top left, top right,
// bottom left and bottom right, a centred cross, ticks every 64 pixels along the edges, numbered every 128 along the
// top and the left, and the build's name. It runs until Back on controller 1, logging the display's registers once
// its frames are up, so a run shows what the display was set to.

#ifndef CALIBRATION_BUILD
#define CALIBRATION_BUILD "unnamed build"
#endif

enum {
	// The text's size below this width is halved.
	WIDE = 1000,
	BUFFERS = 2,
	SWAP_INTERVAL = 1,
	BEGIN_TIMEOUT_MS = 1000,
	LOG_AT_FRAME = 60,
	STATS_EVERY_FRAMES = 600,
	CORNER = 48,
	CORNER_INSET = 3,
	TICK = 64,
	TICK_LENGTH = 16,
	LABEL_EVERY = 128,
	CROSS_HALF_WIDTH = 1,
	TEXT_SCALE = 2,
	LABEL_SCALE = 1,
	LINE_BYTES = 96,
	FIRST_PRINTABLE = 0x20,
	LAST_PRINTABLE = 0x7E,
	LEFT_BIT = 0x8000,
	BACKGROUND = 0xFF303040,
	WHITE = 0xFFFFFFFF,
	RED = 0xFFFF0000,
	GREEN = 0xFF00FF00,
	BLUE = 0xFF0000FF,
	YELLOW = 0xFFFFFF00,
	CYAN = 0xFF00FFFF,
};

static volatile uint32_t *frame_pixels;
static char variant_label[LINE_BYTES] = "A: next scaler variant";
static uint32_t frame_width;
static uint32_t frame_height;

// The display reads a word's bytes as B, G, R, A (docs/HARDWARE.md, "A title's buffer on screen").
static void put(uint32_t x, uint32_t y, uint32_t argb)
{
	if (x < frame_width && y < frame_height)
		frame_pixels[tiled_index(x, y, frame_width)] = __builtin_bswap32(argb);
}

static void rect(uint32_t x0, uint32_t y0, uint32_t width, uint32_t height, uint32_t argb)
{
	for (uint32_t y = y0; y < y0 + height; y++)
		for (uint32_t x = x0; x < x0 + width; x++)
			put(x, y, argb);
}

// ASCII from src/text_font.h, whose glyphs 1 to 95 are code points 0x20 to 0x7E.
static void text(uint32_t x, uint32_t y, uint32_t scale, uint32_t argb, const char *string)
{
	for (; *string; string++, x += 10 * scale) {
		const uint32_t c = (uint8_t)*string;
		const uint32_t glyph = c >= FIRST_PRINTABLE && c <= LAST_PRINTABLE ? c - FIRST_PRINTABLE + 1 : 0;
		for (uint32_t row = 0; row < TEXT_FONT_ROWS; row++) {
			const uint32_t bits = text_font_rows[glyph][row];
			for (uint32_t column = 0; column < 16; column++) {
				if (bits & (LEFT_BIT >> column))
					rect(x + column * scale, y + row * scale, scale, scale, argb);
			}
		}
	}
}

static void draw(const VIDEO_MODE *mode, bool letterboxed)
{
	rect(0, 0, frame_width, frame_height, BACKGROUND);
	for (uint32_t x = 0; x < frame_width; x++) {
		put(x, 0, WHITE);
		put(x, frame_height - 1, WHITE);
	}
	for (uint32_t y = 0; y < frame_height; y++) {
		put(0, y, WHITE);
		put(frame_width - 1, y, WHITE);
	}
	rect(CORNER_INSET, CORNER_INSET, CORNER, CORNER, RED);
	rect(frame_width - CORNER_INSET - CORNER, CORNER_INSET, CORNER, CORNER, GREEN);
	rect(CORNER_INSET, frame_height - CORNER_INSET - CORNER, CORNER, CORNER, BLUE);
	rect(frame_width - CORNER_INSET - CORNER, frame_height - CORNER_INSET - CORNER, CORNER, CORNER, YELLOW);
	rect(frame_width / 2 - CROSS_HALF_WIDTH, 0, 2 * CROSS_HALF_WIDTH, frame_height, WHITE);
	rect(0, frame_height / 2 - CROSS_HALF_WIDTH, frame_width, 2 * CROSS_HALF_WIDTH, WHITE);
	char label[LINE_BYTES];
	for (uint32_t x = TICK; x < frame_width; x += TICK) {
		rect(x - 1, 1, 2, TICK_LENGTH, CYAN);
		rect(x - 1, frame_height - 1 - TICK_LENGTH, 2, TICK_LENGTH, CYAN);
		if (x % LABEL_EVERY == 0 && x != frame_width / 2) {
			(void)snprintf(label, sizeof label, "%u", (unsigned)x);
			text(x + 3, TICK_LENGTH + 2, LABEL_SCALE, CYAN, label);
		}
	}
	for (uint32_t y = TICK; y < frame_height; y += TICK) {
		rect(1, y - 1, TICK_LENGTH, 2, CYAN);
		rect(frame_width - 1 - TICK_LENGTH, y - 1, TICK_LENGTH, 2, CYAN);
		if (y % LABEL_EVERY == 0 && y != frame_height / 2) {
			(void)snprintf(label, sizeof label, "%u", (unsigned)y);
			text(TICK_LENGTH + 4, y + 3, LABEL_SCALE, CYAN, label);
		}
	}
	const uint32_t scale = frame_width < WIDE ? 1 : TEXT_SCALE;
	const uint32_t left = frame_width * 9 / 32;
	const uint32_t line = 25 * scale;
	text(left, frame_height * 7 / 36, scale, WHITE, "xsdk display calibration");
	text(left, frame_height * 7 / 36 + line, scale, YELLOW, CALIBRATION_BUILD);
	(void)snprintf(label, sizeof label, "output %ux%u%s, %s", (unsigned)mode->display_width,
		(unsigned)mode->display_height, mode->is_interlaced ? "i" : "p", mode->is_widescreen ? "16:9" : "4:3");
	const uint32_t below = frame_height * 5 / 9;
	text(left, below, scale, WHITE, label);
	(void)snprintf(label, sizeof label, "frame %ux%u, %s", (unsigned)frame_width, (unsigned)frame_height,
		letterboxed ? "letterboxed by xsdk_present" : "not letterboxed");
	text(left, below + line, scale, WHITE, label);
	text(left, below + 2 * line, scale, WHITE, "Back on controller 1 ends it");
	text(left, below + 3 * line, scale, GREEN, variant_label);
	__asm__ volatile("sync" ::: "memory");
}

// The CRTC's window, the graphics surface, and the mode and scaler block, in rows of 8; not the scaler's coefficient
// data port (0x195F), which a read may step.
static void log_registers(const char *when)
{
	static const uint32_t ranges[][2] = { { 0x1800, 0x1818 }, { 0x1840, 0x1850 }, { 0x1948, 0x1980 } };
	for (uint32_t i = 0; i < sizeof ranges / sizeof ranges[0]; i++) {
		for (uint32_t row = ranges[i][0]; row < ranges[i][1]; row += 8) {
			uint32_t v[8];
			for (uint32_t j = 0; j < 8; j++)
				v[j] = row + j == 0x195F ? 0 : gpu_registers[row + j];
			xsdk_log_write("calibration: %s: %04X: %08X %08X %08X %08X %08X %08X %08X %08X", when, (unsigned)row,
				(unsigned)v[0], (unsigned)v[1], (unsigned)v[2], (unsigned)v[3], (unsigned)v[4], (unsigned)v[5],
				(unsigned)v[6], (unsigned)v[7]);
		}
	}
}

static void log_display_information(void)
{
	DISPLAY_INFO info;
	VdGetCurrentDisplayInformation(&info);
	xsdk_log_write(
		"calibration: VdGetCurrentDisplayInformation: front buffer %ux%u, display %ux%u, window overscan "
		"%u %u %u %u, scaled %ux%u",
		(unsigned)info.front_buffer_width, (unsigned)info.front_buffer_height, (unsigned)info.display_width,
		(unsigned)info.display_height, (unsigned)info.display_window_overscan[0],
		(unsigned)info.display_window_overscan[1], (unsigned)info.display_window_overscan[2],
		(unsigned)info.display_window_overscan[3], (unsigned)info.scaler_parameters[4],
		(unsigned)info.scaler_parameters[5]);
}

static void log_stats(uint32_t frame)
{
	XsdkPresentStats stats;
	xsdk_present_stats(&stats);
	xsdk_log_write("calibration: frame %u: %u flips over %u vblanks, %u missed, %u late", (unsigned)frame,
		(unsigned)stats.flips, (unsigned)stats.vblanks, (unsigned)stats.missed, (unsigned)stats.late);
}

static uint16_t buttons(void)
{
	INPUT_STATE input;
	return XamInputGetState(0, 0, &input) == ERROR_SUCCESS ? input.gamepad.buttons : 0;
}

// Scaler settings A steps through on top of xsdk's, to compare on the screen; the label is drawn on the frame.
enum {
	R_DATA_FORMAT = 0x194A,
	R_START = 0x1960,
	R_SIZE = 0x1961,
	R_TAPS = 0x1965,
	R_H_SCALE = 0x196D,
	R_H_PHASE = 0x196E,
	R_V_SCALE = 0x1971,
	R_V_PHASE = 0x1972,
	R_UPDATE = 0x1973,
	R_V_PHASE_BOTTOM = 0x1977,
	R_WIDTH_QUARTER = 0x197A,
	VARIANT_REGISTERS = 11,
};

static const uint32_t variant_registers[VARIANT_REGISTERS] = { R_DATA_FORMAT, R_START, R_SIZE, R_TAPS, R_H_SCALE,
	R_H_PHASE, R_V_SCALE, R_V_PHASE, R_V_PHASE_BOTTOM, R_WIDTH_QUARTER, 0x1964 };
static uint32_t base[VARIANT_REGISTERS];

static uint32_t reg_index(uint32_t r)
{
	for (uint32_t i = 0; i < VARIANT_REGISTERS; i++)
		if (variant_registers[i] == r)
			return i;
	return 0;
}

static uint32_t phase_of(uint32_t taps, uint32_t scale)
{
	return (((taps + 1) << 15) + (scale >> 9)) & ~0x1FFu;
}

static uint32_t window_top;
static uint32_t window_bottom;

// The middle WIDTH x SOURCE of the surface across the output's 640 and its middle LINES.
static void set_area(uint32_t *v, uint32_t width, uint32_t source, uint32_t lines)
{
	const uint32_t output = (base[reg_index(R_SIZE)] & 0xFFFF) * 0x01000000ull / base[reg_index(R_V_SCALE)] + 0.5;
	const uint32_t h = (uint32_t)(((uint64_t)width << 24) / 640) & ~0x1Fu;
	const uint32_t scale = (uint32_t)(((uint64_t)source << 24) / lines) & ~0x1Fu;
	v[reg_index(R_START)] = ((1280 - width) / 2) << 16 | (720 - source) / 2;
	v[reg_index(R_SIZE)] = width << 16 | source;
	v[reg_index(R_H_SCALE)] = h;
	v[reg_index(R_H_PHASE)] = phase_of(2, h);
	v[reg_index(R_WIDTH_QUARTER)] = width / 4 - 1;
	v[reg_index(R_V_SCALE)] = scale;
	v[reg_index(R_V_PHASE)] = phase_of(2, scale);
	v[reg_index(R_V_PHASE_BOTTOM)] = (phase_of(2, scale) + (scale >> 8)) & ~0x1FFu;
	gpu_registers[0x1811] = (output - lines) / 2;
	gpu_registers[0x1812] = output - lines - (output - lines) / 2;
}

// Width, source lines and output lines of each variant after xsdk's own (0).
static const uint16_t areas[][3] = { { 1280, 600, 480 }, { 1280, 720, 540 }, { 1280, 720, 514 },
	{ 1280, 720, 496 }, { 1280, 720, 464 }, { 1280, 720, 450 }, { 960, 720, 432 }, { 960, 720, 360 },
	{ 1280, 576, 576 }, { 1280, 540, 540 } };
enum { VARIANTS = 3 + sizeof areas / sizeof areas[0] };

static VIDEO_MODE shown_mode;

// The kernel's own scaler setup for the whole 1280x720 frame: the whole output widescreen, letterboxed on 4:3.
static void kernel_setup(uint32_t filter)
{
	const uint32_t width = shown_mode.display_width;
	const uint32_t height = shown_mode.display_height;
	const uint32_t lines = shown_mode.is_widescreen ? height : height * 3 / 4;
	static const D3DFILTER_PARAMETERS settings;
	const uint32_t result = VdInitializeScaler(0, 1280u << 16 | 720, (height - lines) / 2, width << 16 | lines,
		1280u << 16 | 720, filter, &settings, filter, &settings);
	(void)snprintf(variant_label, sizeof variant_label, "kernel setup, filter %u, %u lines: %s", (unsigned)filter,
		(unsigned)lines, result ? "set" : "REFUSED");
	xsdk_log_write("calibration: %s", variant_label);
	log_registers("kernel setup");
}

static void apply_variant(uint32_t n)
{
	uint32_t v[VARIANT_REGISTERS];
	memcpy(v, base, sizeof v);
	gpu_registers[R_UPDATE] = 0x10000;
	gpu_registers[0x1811] = window_top;
	gpu_registers[0x1812] = window_bottom;
	if (n == 1 || n == 2) {
		gpu_registers[R_UPDATE] = 0;
		kernel_setup(n == 1 ? 0 : 3);
		return;
	}
	if (n)
		set_area(v, areas[n - 3][0], areas[n - 3][1], areas[n - 3][2]);
	for (uint32_t i = 0; i < VARIANT_REGISTERS; i++)
		gpu_registers[variant_registers[i]] = v[i];
	gpu_registers[R_UPDATE] = 0;
	if (n)
		(void)snprintf(variant_label, sizeof variant_label, "variant %u: %ux%u to %u lines, %.2f down", (unsigned)n,
			(unsigned)areas[n - 3][0], (unsigned)areas[n - 3][1], (unsigned)areas[n - 3][2],
			(double)areas[n - 3][1] / areas[n - 3][2]);
	else
		(void)snprintf(variant_label, sizeof variant_label, "variant 0: xsdk's settings");
	xsdk_log_write("calibration: %s: 194A=%X 1960=%08X 1961=%08X 1965=%03X 196D=%08X 196E=%05X 1971=%08X 1972=%05X "
				   "1977=%05X 197A=%X",
		variant_label, (unsigned)v[0], (unsigned)v[1], (unsigned)v[2], (unsigned)v[3], (unsigned)v[4], (unsigned)v[5],
		(unsigned)v[6], (unsigned)v[7], (unsigned)v[8], (unsigned)v[9]);
}

int main(void)
{
	xsdk_log_write("calibration: %s", CALIBRATION_BUILD);
	test_mode_from_name();
	VIDEO_MODE mode;
	VdQueryVideoMode(&mode);
	shown_mode = mode;
	xsdk_log_write("calibration: VdQueryVideoMode %ux%u, interlaced %u, widescreen %u, %.3f Hz",
		(unsigned)mode.display_width, (unsigned)mode.display_height, (unsigned)mode.is_interlaced,
		(unsigned)mode.is_widescreen, (double)mode.refresh_rate);
	log_display_information();
	log_registers("at start");
	NTSTATUS status = xsdk_gpu_open();
	uint32_t width = 0;
	uint32_t height = 0;
	if (NT_SUCCESS(status))
		status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	if (!NT_SUCCESS(status) || !width || !height) {
		xsdk_log_write(
			"calibration: FAILED to open: 0x%08X, %ux%u", (unsigned)status, (unsigned)width, (unsigned)height);
		return 1;
	}
	xsdk_log_write("calibration: the frame is %ux%u", (unsigned)width, (unsigned)height);
	frame_width = width;
	frame_height = height;
	const bool letterboxed = xsdk_display_letterboxed();
	uint32_t frame = 0;
	uint32_t variant = 0;
	uint32_t redraw = BUFFERS;
	uint16_t held = 0;
	for (;; frame++) {
		const uint16_t now = buttons();
		if (now & INPUT_GAMEPAD_BACK)
			break;
		if (frame == LOG_AT_FRAME + 1)
		{
			for (uint32_t i = 0; i < VARIANT_REGISTERS; i++)
				base[i] = gpu_registers[variant_registers[i]];
			window_top = gpu_registers[0x1811];
			window_bottom = gpu_registers[0x1812];
		}
		if (frame > LOG_AT_FRAME + 1 && now & ~held & INPUT_GAMEPAD_A) {
			variant = (variant + 1) % VARIANTS;
			apply_variant(variant);
			redraw = BUFFERS;
		}
		held = now;
		uint32_t address;
		status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
		if (!NT_SUCCESS(status)) {
			xsdk_log_write("calibration: FAILED, xsdk_present_begin returned 0x%08X at frame %u", (unsigned)status,
				(unsigned)frame);
			log_registers("failed");
			break;
		}
		if (redraw) {
			frame_pixels = xsdk_present_pixels(address);
			draw(&mode, letterboxed);
			redraw--;
		}
		xsdk_present_end();
		if (frame == LOG_AT_FRAME) {
			log_stats(frame);
			log_registers("shown");
		} else if (frame % STATS_EVERY_FRAMES == 0) {
			log_stats(frame);
		}
	}
	log_stats(frame);
	xsdk_present_close();
	status = xsdk_gpu_close();
	xsdk_log_write("calibration: done, xsdk_gpu_close 0x%08X", (unsigned)status);
	return 0;
}
