// What the demos share: opening the GPU and the display, the frame loop, and the check that the two halves match.
#ifndef DEMO_H
#define DEMO_H

#include <stdbool.h>
#include <stdint.h>

enum {
	CORNER_FLOATS = 6,
	CORNER_BYTES = CORNER_FLOATS * 4,
	QUAD_CORNERS = 6,
	DEMO_MAX_WIDTH = 1280,
	DEMO_FRAMES_A_SECOND = 60,
};

// A quad from (left, bottom) to (right, top), -1 to 1, each corner's place given by its corners' values.
void demo_quad(float (*corners)[CORNER_FLOATS], const float bounds[4], const float low[4], const float high[4]);
// Writes floats into GPU memory and drops the GPU's cached copy.
void demo_write(volatile uint32_t *memory, const void *data, uint32_t size_bytes);
// Waits until the GPU has drawn all that's queued.
bool demo_wait(void);

// Row y of a drawn frame, each pixel's bytes B, G, R, A from the top (docs/HARDWARE.md, "A title's buffer on screen").
bool demo_row(uint32_t address, uint32_t width, uint32_t height, uint32_t y, uint32_t *row);
// Logs how much of the left half differs from the right: none of it where the build draws right.
void demo_compare_halves(uint32_t address, uint32_t width, uint32_t height, uint32_t frame);

// Each demo's own part: its shaders and vertices, then a frame's draws, seconds in.
bool demo_make(void);
void demo_draw(float seconds, uint32_t frame);
// Logs whether the frame at address, already drawn, is what it should be.
void demo_check(uint32_t address, uint32_t width, uint32_t height, uint32_t frame);
// Before the GPU closes, for a demo built with DEMO_ENDS.
void demo_end(void);

#endif
