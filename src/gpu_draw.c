// The draw state below comes from libxenon:drivers/xenos/xe.c, rewritten with Xenia's register names.
// libxenon carries this notice:
//
// Copyright (c) 2009, free60.org
// USB Stack Copyright (c) 2000,2001,2002,2003,2005, Broadcom Corporation
//
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//     * Redistributions of source code must retain the above copyright
//       notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above copyright
//       notice, this list of conditions and the following disclaimer in the
//       documentation and/or other materials provided with the distribution.
//     * Neither the name of the copyright holder nor the names of its
//       contributors may be used to endorse or promote products derived
//       from this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY free60.org ''AS IS'' AND ANY
// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL free60.org BE LIABLE FOR ANY
// DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
// (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
// LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
// ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE

#include "xsdk/gpu.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include "gpu_private.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"

enum {
	DRAW_MAX_DWORDS = 96,
	// What each call that runs per draw writes, in place: a type-0 packet is its header and a dword a register.
	INVALIDATE_DWORDS = 2,
	IM_LOAD_DWORDS = 3,
	PROGRAM_DWORDS = 1 + 3,
	HIZ_CONTROL_DWORDS = 2,
	VERTICES_DWORDS = 1 + 6 + 1 + 3,
	TEXTURE_DWORDS = 1 + 6,
	DRAW_DWORDS = 2,
	DRAW_INDEXED_DWORDS = 5,
	DEPTH_STENCIL_DWORDS = 2 * 2 + 3,
	// RB_BLENDCONTROL0 and RB_COLORCONTROL in one packet, then RB_COLOR_MASK.
	BLEND_DWORDS = 1 + 2 + 2,
	BLEND_CONSTANT_DWORDS = 1 + 4,
	RASTER_DWORDS = 2 + 1 + 4,
	// PA_CL_CLIP_CNTL, put ahead of PA_SU_SC_MODE_CNTL in its packet.
	RASTER_CLIP_DWORDS = 1,
	SCISSOR_DWORDS = 1 + 2,
	VIEWPORT_DWORDS = 1 + 6,
	CLIP_CONTROL_DWORDS = 2,
	CLIP_PLANE_DWORDS = 1 + XSDK_CLIP_PLANES * 4,
	// A visibility query's begin: its register and packet; its end: the packet, the register, the wait and the copy.
	VISIBILITY_BEGIN_DWORDS = 2 + 2,
	VISIBILITY_END_DWORDS = 2 + 2 + 2 + 3,
	// eDRAM tiles of samples (xenia:src/xenia/gpu/xenos.h:414-416).
	TILE_WIDTH = 80,
	TILE_HEIGHT = 16,
	// A resolve's width is whole columns of 32 pixels.
	RESOLVE_COLUMN = 32,
	// The largest targets the hierarchical buffer was checked at, 1280x1024 at 1 sample (milestone 30) and 1280x256 at
	// 4 (results/2026-10-20-milestone-44-step-3/probe_msaa_default.log), so rows times samples up to 1024; past 1280
	// wide, at a 2048 pitch, it rejected pixels it shouldn't (docs/HARDWARE.md, "Render passes past eDRAM in the
	// layer, milestone 44").
	HIZ_MOST_WIDTH = 1280,
	HIZ_MOST_SAMPLE_ROWS = 1024,
	// RB_SURFACE_INFO's fields (xenia:src/xenia/gpu/registers.h:670-679).
	SURFACE_SAMPLES_SHIFT = 16,
	SURFACE_HIZ_PITCH_SHIFT = 18,
	// RB_COLOR_INFO's color_format (xenia:src/xenia/gpu/registers.h:736-750).
	COLOR_FORMAT_SHIFT = 16,
	// RB_DEPTHCONTROL to RB_BLENDCONTROL3 (xenia:src/xenia/gpu/register_table.inc:536-547).
	CONTROL_REGISTERS_ALL = 12,
	// A colour target's red, green, blue and alpha bits in RB_COLOR_MASK (xenia:src/xenia/gpu/registers.h:755-777).
	COLOR_MASK_BITS = 4,
	EDRAM_MODE_COLOR_DEPTH = 4,
	// Depth alone, as retail titles draw depth-only passes (xenia:src/xenia/gpu/xenos.h:886-910).
	EDRAM_MODE_DEPTH_ONLY = 5,
	// libxenon's control state from RB_DEPTHCONTROL on, less depth and culling (xe.c:1403-1416).
	BLEND_ONE_ZERO = 0x00010001,
	CLIP_D3D_SPACE = 0x00080000,
	// PA_CL_CLIP_CNTL's clip_disable (xenia:src/xenia/gpu/registers.h:547).
	CLIP_DISABLE = 1 << 16,
	SC_MODE_WINDOW_OFFSET_NO_CULL = 0x00010000,
	VTE_VIEWPORT_AND_W0 = 0x0000043F,
	STENCIL_MASKS = 0x00FFFF00,
	// SQ_INTERPOLATOR_CNTL's sampling_pattern over its param_shade, a bit an interpolator each
	// (xenia:src/xenia/gpu/registers.h:247).
	INTERPOLATE_ALL_AT_CENTERS = 0xFFFFFFFF,
	// SQ_CONTEXT_MISC's sc_sample_cntl (xenia:src/xenia/gpu/registers.h:157; xenos.h:804-808).
	SAMPLE_CNTL_MASK = 3 << 2,
	SAMPLE_CNTL_CENTERS_ONLY = 1 << 2,
	// SQ_PROGRAM_CNTL's ps_export_mode is 3, not 2, for a pixel shader that writes depth (docs/HARDWARE.md).
	PS_EXPORT_DEPTH = 1 << 27,
	MAX_VERTEX_INDEX = 0x00FFFFFF,
	// Stream 0's vertex fetch constant and libxenon's fetch word: type 3, k8in32, bit 28 (xe.c:1181-1185, 1965).
	VERTEX_FETCH_CONSTANT = 95,
	// Vertex fetch constants go in threes (xenia:src/xenia/gpu/xenos.h:1288-1315).
	FETCHES_PER_GROUP = 3,
	VERTEX_FETCH_DWORDS = 2,
	FETCH_GROUP_DWORDS = 6,
	// The dword of a texture fetch constant whose levels its texture and sampler both clamp (src/texture.c).
	TEXTURE_LEVELS_DWORD = 4,
	LAST_GROUP = VERTEX_FETCH_CONSTANT / FETCHES_PER_GROUP,
	STREAM_GROUPS = LAST_GROUP - (VERTEX_FETCH_CONSTANT - (XSDK_VERTEX_STREAMS - 1)) / FETCHES_PER_GROUP + 1,
	// A texture fetch takes a 5-bit fetch constant index (xenia:src/xenia/gpu/ucode.h:789-790).
	TEXTURE_SLOTS = 32,
	VERTEX_FETCH_TYPE = 3,
	VERTEX_FETCH_8IN32 = 1 << 28 | 2,
	VERTEX_FETCH_SIZE_SHIFT = 2,
	AUTO_INDEX = 2 << 6,
	VERTEX_COUNT_SHIFT = 16,
	// The initiator's index_size bit and the size's 8-in-16 swap (xenia:src/xenia/gpu/registers.h:300-327).
	INDEX_32_BIT_SHIFT = 11,
	DMA_SWAP_8IN16 = 1 << 30,
	MAX_INDICES = 0xFFFF,
	MAX_16_BIT_INDEX = 0xFFFF,
	// RB_DEPTHCONTROL's fields and RB_STENCILREFMASK's bytes (xenia:src/xenia/gpu/registers.h:799-834).
	STENCIL_ENABLE = 1 << 0,
	Z_ENABLE = 1 << 1,
	Z_WRITE_ENABLE = 1 << 2,
	ZFUNC_SHIFT = 4,
	BACKFACE_ENABLE = 1 << 7,
	STENCILFUNC_SHIFT = 8,
	STENCILFAIL_SHIFT = 11,
	STENCILZPASS_SHIFT = 14,
	STENCILZFAIL_SHIFT = 17,
	STENCILFUNC_BF_SHIFT = 20,
	STENCILFAIL_BF_SHIFT = 23,
	STENCILZPASS_BF_SHIFT = 26,
	STENCILZFAIL_BF_SHIFT = 29,
	STENCILMASK_SHIFT = 8,
	STENCILWRITEMASK_SHIFT = 16,
	COMPARE_MASK = 7,
	// Both faces' fail operations; a back face's are 0 unless two-sided.
	STENCIL_FAIL_OPS =
		7 << STENCILFAIL_SHIFT | 7 << STENCILZFAIL_SHIFT | 7 << STENCILFAIL_BF_SHIFT | 7u << STENCILZFAIL_BF_SHIFT,
	// RB_DEPTH_CLEAR's 0.5, depth above the stencil.
	DEPTH_CLEAR_HALF = 0x80000000,
	// RB_BLENDCONTROL's fields (xenia:src/xenia/gpu/registers.h:780-794).
	COLOR_COMB_FCN_SHIFT = 5,
	COLOR_DESTBLEND_SHIFT = 8,
	ALPHA_SRCBLEND_SHIFT = 16,
	ALPHA_COMB_FCN_SHIFT = 21,
	ALPHA_DESTBLEND_SHIFT = 24,
	// RB_COLORCONTROL's alpha_to_mask_enable and its four 2-bit offsets (xenia:src/xenia/gpu/registers.h:682-731); 2
	// in each makes a quad's pixels cover alike (results/2026-10-20-milestone-44-step-4/probe_msaa_atoc_sym_4.log).
	ALPHA_TO_MASK_ENABLE = 1 << 4,
	ALPHA_TO_MASK_OFFSETS = 0xFFu << 24,
	ALPHA_TO_MASK_SYMMETRIC = 0xAAu << 24,
	// PA_SU_SC_MODE_CNTL's fields (registers.h:456-486); libxenon keeps the window offset on (xe.c:1403-1416).
	CULL_FRONT = 1 << 0,
	CULL_BACK = 1 << 1,
	FACE_CLOCKWISE = 1 << 2,
	// poly_mode's dual mode draws each face as its polygon type, lines 1 and points 0 (xenos.h:846-859).
	POLY_MODE_DUAL = 1 << 3,
	POLYMODE_FRONT_PTYPE_SHIFT = 5,
	POLYMODE_BACK_PTYPE_SHIFT = 8,
	POLYGON_TYPE_POINTS = 0,
	POLYGON_TYPE_LINES = 1,
	POLY_OFFSET_FRONT_ENABLE = 1 << 11,
	POLY_OFFSET_BACK_ENABLE = 1 << 12,
	MSAA_ENABLE = 1 << 15,
	VTX_WINDOW_OFFSET_ENABLE = 1 << 16,
	// The slope scale register counts 1/16-pixel subpixels (xenia:src/xenia/gpu/xenos.h:404-407).
	SUBPIXELS_PER_PIXEL = 16,
	SCISSOR_Y_SHIFT = 16,
	// PA_SC_VIZ_QUERY's fields (xenia:src/xenia/gpu/registers.h:517-531), and VIZ_QUERY's end of a query
	// (command_processor.cc:1601-1633).
	VIZ_QUERY_ENA = 1,
	VIZ_QUERY_ID_SHIFT = 1,
	VIZ_QUERY_END = 0x100,
	VISIBILITY_IDS_PER_WORD = 32,
};

static uint32_t float_bits(float value)
{
	uint32_t bits;
	memcpy(&bits, &value, sizeof bits);
	return bits;
}

// PA_SC_AA_CONFIG: the samples less one, and the farthest from a pixel's centre in 16ths from bit 13
// (Linux:drivers/gpu/drm/msm/registers/adreno/a2xx.xml:1540-1543); libxenon's 2 and 4 fail (docs/HARDWARE.md).
static const uint32_t aa_configs[] = { 0, 0x00008001, 0x0000C003 };
// RB_COPY_CONTROL's copy_sample_select: sample 0, or the average of samples 0-1 or 0-3
// (xenia:src/xenia/gpu/registers.h:858; xenos.h:1000-1008), as libxenon picks them (xe.c:1096-1105).
static const uint32_t copy_sample_selects[] = { 0, 4, 6 };

// The last target's samples a pixel, and where xsdk_gpu_set_target_samples_at put its colour and depth, in eDRAM tiles.
static uint32_t target_samples = 1;
static bool target_placed;
static uint32_t placed_depth_tile;
// Its colour targets, the first's tile kept only when placed.
static XsdkColorTarget color_targets[XSDK_COLOR_TARGETS] = { { .format = XSDK_TARGET_8_8_8_8 } };
static uint32_t color_target_count = 1;
// A tiled pass's target that draws depth alone, its colour target 0 nowhere.
static bool depth_only;
// A resolve leaves eDRAM copying with the viewport transform off, where a draw hung the GPU (docs/HARDWARE.md).
static bool target_undone;
// The predicate bit the draws carry, header bit 0 (xenia:src/xenia/gpu/command_processor.cc:704-713).
static uint32_t draw_predicate;
// The viewport's size in pixels, as the last target or viewport set it, for src/text.c.
static float viewport_width;
static float viewport_height;

typedef struct {
	uint32_t pitch_tiles;
	uint32_t height;
	uint32_t samples;
	uint32_t depth_tile;
} Surface;

// Whether the hierarchical buffer bounds the depth of the surface it was last cleared for, and from which side.
static bool hiz_kept;
static bool hiz_greater;
static Surface hiz_surface;
// The pixel shader set writes depth, and the depth setting set: the buffer's control follows both.
static bool pixel_writes_depth;
static uint32_t depth_control_set;
// PA_CL_CLIP_CNTL as the clip planes and raster state last set it, and whether the GPU may hold another.
static uint32_t clip_control = CLIP_D3D_SPACE;
static bool clip_control_stale;

#ifdef XSDK_MSAA_PROBE
// Milestone 44 step 3's probe (tests/probe_msaa.c) of what xsdk refuses or never sends at 2 and 4 samples: a resolve's
// copy sample select, UINT32_MAX for xsdk's.
static uint32_t probe_sample_select = UINT32_MAX;
#endif

// MsaaSamples, 0 to 2 for 1, 2 and 4 samples (xenia:src/xenia/gpu/xenos.h:288-292).
static uint32_t samples_log2(uint32_t samples)
{
	return samples / 2;
}

// A pixel's 2 samples sit one above the other, its 4 two by two (xenia:src/xenia/gpu/shaders/edram.xesli:27-32).
static uint32_t samples_across(uint32_t samples)
{
	return samples == 4 ? 2 : 1;
}

// An even number of tiles across (xe.c:998-1036), over whole resolve columns, so resolving a texture's pitch reads the
// rows where its draws put them.
static uint32_t tiles_across(uint32_t width, uint32_t samples)
{
	const uint32_t columns = (width + RESOLVE_COLUMN - 1) & ~(uint32_t)(RESOLVE_COLUMN - 1);
	return ((columns * samples_across(samples) + TILE_WIDTH - 1) / TILE_WIDTH + 1) & ~1u;
}

uint32_t xsdk_gpu_target_sample_tiles(uint32_t width, uint32_t height, uint32_t samples)
{
	assert(samples == 1 || samples == 2 || samples == 4);
	const uint32_t rows = height * (samples / samples_across(samples));
	return tiles_across(width, samples) * ((rows + TILE_HEIGHT - 1) / TILE_HEIGHT);
}

static Surface surface_of(uint32_t width, uint32_t height)
{
	const uint32_t depth_tile = target_placed ? placed_depth_tile : 0;
	return (Surface){ tiles_across(width, target_samples), height, target_samples, depth_tile };
}

static bool is_hiz_surface(uint32_t width, uint32_t height)
{
	const Surface surface = surface_of(width, height);
	return surface.pitch_tiles == hiz_surface.pitch_tiles && surface.height == hiz_surface.height &&
		surface.samples == hiz_surface.samples && surface.depth_tile == hiz_surface.depth_tile;
}

// A resolve's clear bounds the buffer right only where the resolved width is the surface's pitch: 16x16 and 8x8
// targets, 32 resolved across a pitch of 160, kept it right in their top 4 rows alone, the rest rejecting what drew
// there (vulkan4xenon's small depth test on the console, Z:/Xbox-360-SDK/local/m66/runs/v4x_round15/test).
bool xsdk_gpu_hiz_fits(uint32_t width, uint32_t height)
{
	return width <= HIZ_MOST_WIDTH && height * target_samples <= HIZ_MOST_SAMPLE_ROWS &&
		tiles_across(width, target_samples) * TILE_WIDTH == width * samples_across(target_samples);
}

void xsdk_gpu_hiz_cleared(uint32_t width, uint32_t height, uint32_t depth_clear)
{
	hiz_surface = surface_of(width, height);
	hiz_kept = xsdk_gpu_hiz_fits(width, height);
	// Reversed depth clears to 0 and tests greater-than.
	hiz_greater = depth_clear < DEPTH_CLEAR_HALF;
}

void xsdk_gpu_hiz_drop(void)
{
	hiz_kept = false;
}

uint32_t xsdk_gpu_target_tiles(uint32_t width, uint32_t height)
{
	return xsdk_gpu_target_sample_tiles(width, height, 1);
}

// A 64-bit target's rows take twice the tiles (xenia:src/xenia/gpu/xenos.h:321-326, 427-437).
static bool is_64_bit(uint32_t format)
{
	return format == XSDK_TARGET_16_16_16_16 || format == XSDK_TARGET_16_16_16_16_FLOAT;
}

// At 2 and 4 samples too (results/2026-10-20-milestone-44-step-3/probe_msaa_default.log, "takes N eDRAM tiles").
uint32_t xsdk_gpu_color_target_sample_tiles(uint32_t width, uint32_t height, uint32_t format, uint32_t samples)
{
	return xsdk_gpu_target_sample_tiles(width, height, samples) << is_64_bit(format);
}

uint32_t xsdk_gpu_color_target_tiles(uint32_t width, uint32_t height, uint32_t format)
{
	return xsdk_gpu_color_target_sample_tiles(width, height, format, 1);
}

// The float formats but 7e3 resolve between the samples' steps at 2 and 4 samples
// (results/2026-10-20-milestone-44-step-3/probe_msaa_default.log, "between steps").
bool xsdk_gpu_target_takes_samples(uint32_t format, uint32_t samples)
{
	return samples == 1 ||
		(format != XSDK_TARGET_16_16_FLOAT && format != XSDK_TARGET_16_16_16_16_FLOAT &&
			format != XSDK_TARGET_32_FLOAT);
}

uint32_t xsdk_gpu_color_target_format(uint32_t target)
{
	assert(target < color_target_count);
	return color_targets[target].format;
}

// Depth averages under the averaging selects too, so its resolves copy sample 0, one sample's depth
// (results/2026-10-20-milestone-44-step-3/probe_msaa_depth_4.log).
uint32_t xsdk_gpu_copy_sample_select(bool depth)
{
#ifdef XSDK_MSAA_PROBE
	if (probe_sample_select != UINT32_MAX)
		return probe_sample_select;
#endif
	return depth ? 0 : copy_sample_selects[samples_log2(target_samples)];
}

// As libxenon sets it (xe.c:1411-1412): without msaa_enable the console's edges don't blend (docs/HARDWARE.md).
static uint32_t msaa_enable(void)
{
	return target_samples > 1 ? MSAA_ENABLE : 0;
}

// A colour target as RB_COLOR_INFO takes it; unplaced, after the depth.
static uint32_t color_info(uint32_t target, uint32_t target_tiles)
{
	const XsdkColorTarget *const color = &color_targets[target];
	const uint32_t tile = target_placed ? color->tile : target_tiles;
	assert(tile + (target_tiles << is_64_bit(color->format)) <= XSDK_EDRAM_TILES);
	return tile | color->format << COLOR_FORMAT_SHIFT;
}

// Xe_SetRenderTarget's layout unless placed: depth then colour, as many tiles each (xe.c:998-1036). Colour targets from
// first take RB_COLOR_INFO, then RB_COLOR1_INFO to RB_COLOR3_INFO after RB_DEPTH_INFO
// (xenia:src/xenia/gpu/register_table.inc:481-485).
static void put_surface(GpuPackets *packets, uint32_t width, uint32_t height, uint32_t first, uint32_t count)
{
	const uint32_t target_tiles = xsdk_gpu_target_sample_tiles(width, height, target_samples);
	const uint32_t depth_tile = target_placed ? placed_depth_tile : 0;
	assert(depth_tile + target_tiles <= XSDK_EDRAM_TILES);
	// The pitch counts pixels (xenia:src/xenia/gpu/xenos.h:426-437).
	const uint32_t edram_pitch = tiles_across(width, target_samples) * TILE_WIDTH / samples_across(target_samples);
	uint32_t surface[2 + XSDK_COLOR_TARGETS] = { edram_pitch | samples_log2(target_samples) << SURFACE_SAMPLES_SHIFT |
			edram_pitch << SURFACE_HIZ_PITCH_SHIFT,
		color_info(first, target_tiles), depth_tile };
	for (uint32_t i = 1; i < count; i++)
		surface[2 + i] = color_info(first + i, target_tiles);
	gpu_put_registers(packets, RB_SURFACE_INFO, surface, count > 1 ? 2 + count : 3);
	// Resolves too take the target's samples here, else they miss pixels or copy zeros (docs/HARDWARE.md).
	gpu_put_register(packets, PA_SC_AA_CONFIG, aa_configs[samples_log2(target_samples)]);
	gpu_put_register(packets, PA_SC_AA_MASK, 0xFFFF);
}

// A resolve copies colour target 0, so the target it resolves goes there.
void xsdk_gpu_put_surface(GpuPackets *packets, uint32_t width, uint32_t height, uint32_t target)
{
	assert(target < color_target_count);
	put_surface(packets, width, height, target, 1);
}

// Xe_pSetState's control and miscellaneous state (xe.c:1688-1744), the surface laid out for rows rows.
static void put_target(uint32_t width, uint32_t height, uint32_t rows)
{
	assert(!xsdk_gpu_tiling());
	// Then RB_BLENDCONTROL1 to 3 after RB_MODECONTROL, for more than one colour target.
	const uint32_t control[] = { 0, BLEND_ONE_ZERO, COLOR_CONTROL, 0, CLIP_D3D_SPACE,
		SC_MODE_WINDOW_OFFSET_NO_CULL | msaa_enable(), VTE_VIEWPORT_AND_W0, 0,
		depth_only ? EDRAM_MODE_DEPTH_ONLY : EDRAM_MODE_COLOR_DEPTH, BLEND_ONE_ZERO, BLEND_ONE_ZERO, BLEND_ONE_ZERO };
	// The index range, and the offset added to each index: 0, set here rather than before every draw as libxenon
	// does (xe.c:191-200), as every draw has a target set after anything that could change it.
	const uint32_t indices[] = { MAX_VERTEX_INDEX, 0, 0 };
	// The stencil masks, alpha reference 0, then a viewport over the target with z from 0 to 1.
	const uint32_t viewport[] = { STENCIL_MASKS, STENCIL_MASKS, 0, float_bits(width / 2.0f), float_bits(width / 2.0f),
		float_bits(-(float)height / 2.0f), float_bits(height / 2.0f), float_bits(1.0f), 0 };
	// Xe_pStuff's zeros before every draw (xe.c:1233-1238).
	const uint32_t polygon_offset[8] = { 0 };
	// The buffer is laid out by the surface, which another target's depth may also overlap.
	if (!is_hiz_surface(width, rows))
		hiz_kept = false;
	uint32_t dwords[DRAW_MAX_DWORDS];
	GpuPackets packets = { .dwords = dwords, .count = 0, .capacity = DRAW_MAX_DWORDS };
	gpu_put_registers(&packets, PA_SU_POLY_OFFSET_FRONT_SCALE, polygon_offset, 8);
	gpu_put_registers(&packets, RB_DEPTHCONTROL, control, color_target_count > 1 ? CONTROL_REGISTERS_ALL : 9);
	xsdk_gpu_put_window(&packets, width, height);
	put_surface(&packets, width, rows, 0, color_target_count);
	gpu_put_register(&packets, COHER_DEST_BASE_1, 0);
	gpu_put_register(&packets, COHER_DEST_BASE_7, 0);
	gpu_put_registers(&packets, VGT_MAX_VTX_INDX, indices, 3);
	gpu_put_register(&packets, RB_COLOR_MASK, depth_only ? 0 : (1u << COLOR_MASK_BITS * color_target_count) - 1);
	gpu_put_registers(&packets, RB_STENCILREFMASK_BF, viewport, 9);
	xsdk_gpu_write(&packets);
	clip_control = CLIP_D3D_SPACE;
	clip_control_stale = false;
	viewport_width = (float)width;
	viewport_height = (float)height;
	xsdk_gpu_tiles_forget();
	// A recorded target is set when its buffer runs, not now.
	if (!xsdk_gpu_recording())
		target_undone = false;
}

void xsdk_gpu_undo_target(void)
{
	target_undone = true;
	xsdk_gpu_tiles_forget();
}

void xsdk_gpu_set_target_samples(uint32_t width, uint32_t height, uint32_t samples)
{
	assert(samples == 1 || samples == 2 || samples == 4);
	target_samples = samples;
	target_placed = false;
	depth_only = false;
	color_targets[0] = (XsdkColorTarget){ .format = XSDK_TARGET_8_8_8_8 };
	color_target_count = 1;
	put_target(width, height, height);
}

void xsdk_gpu_set_target(uint32_t width, uint32_t height)
{
	xsdk_gpu_set_target_samples(width, height, 1);
}

// A base is any tile: Xenia adds it to each pixel's tile, wrapping (xenia:src/xenia/gpu/draw_util.cc:1111-1138).
void xsdk_gpu_set_target_samples_at(
	uint32_t width, uint32_t height, uint32_t samples, uint32_t color_tile, uint32_t depth_tile)
{
	assert(samples == 1 || samples == 2 || samples == 4);
	target_samples = samples;
	target_placed = true;
	depth_only = false;
	color_targets[0] = (XsdkColorTarget){ .format = XSDK_TARGET_8_8_8_8, .tile = color_tile };
	color_target_count = 1;
	placed_depth_tile = depth_tile;
	put_target(width, height, height);
}

void xsdk_gpu_set_target_at(uint32_t width, uint32_t height, uint32_t color_tile, uint32_t depth_tile)
{
	xsdk_gpu_set_target_samples_at(width, height, 1, color_tile, depth_tile);
}

// No colour targets keeps colour target 0, unwritten, on the depth's tiles.
static void hold_targets(const XsdkColorTarget *targets, uint32_t count, uint32_t depth_tile, uint32_t samples)
{
	assert(count <= XSDK_COLOR_TARGETS && (samples == 1 || samples == 2 || samples == 4));
	target_samples = samples;
	target_placed = true;
	depth_only = !count;
	color_targets[0] = (XsdkColorTarget){ .format = XSDK_TARGET_8_8_8_8, .tile = depth_tile };
	memcpy(color_targets, targets, count * sizeof *targets);
	color_target_count = count ? count : 1;
	placed_depth_tile = depth_tile;
}

void xsdk_gpu_set_targets_samples(uint32_t width, uint32_t height, uint32_t samples, const XsdkColorTarget *targets,
	uint32_t count, uint32_t depth_tile)
{
	assert(count >= 1);
	for (uint32_t i = 0; i < count; i++)
		assert(xsdk_gpu_target_takes_samples(targets[i].format, samples));
	hold_targets(targets, count, depth_tile, samples);
	put_target(width, height, height);
}

void xsdk_gpu_set_targets(
	uint32_t width, uint32_t height, const XsdkColorTarget *targets, uint32_t count, uint32_t depth_tile)
{
	xsdk_gpu_set_targets_samples(width, height, 1, targets, count, depth_tile);
}

#ifdef XSDK_MSAA_PROBE
// xsdk_gpu_set_targets_samples with the formats it refuses at 2 and 4 samples too.
void xsdk_probe_msaa_targets(uint32_t width, uint32_t height, const XsdkColorTarget *targets, uint32_t count,
	uint32_t depth_tile, uint32_t samples)
{
	assert(count >= 1);
	hold_targets(targets, count, depth_tile, samples);
	put_target(width, height, height);
}

void xsdk_probe_msaa_select(uint32_t select)
{
	probe_sample_select = select;
}
#endif

void xsdk_gpu_set_band_targets(uint32_t width, uint32_t height, uint32_t rows, uint32_t samples,
	const XsdkColorTarget *targets, uint32_t count, uint32_t depth_tile, bool queued)
{
	hold_targets(targets, count, depth_tile, samples);
	// Each band's target, set as it runs, turns the planes and depth clamp off before the pass's draws.
	clip_control = CLIP_D3D_SPACE;
	if (queued)
		put_target(width, height, rows);
}

// IM_LOAD takes address | type, then the size in dwords (xenia:src/xenia/gpu/command_processor.cc:1535-1539).
static void put_im_load(GpuPackets *packets, const XsdkShader *shader)
{
	gpu_put_type3(packets, PM4_IM_LOAD, 2);
	gpu_put(packets, shader->address | shader->type);
	gpu_put(packets, shader->dword_count);
}

// The microcode the GPU holds, by address, so a shader loaded isn't loaded again; 0 when it isn't known. Setting the
// same program again cost the GPU 0.11 us a draw, and loading both shaders where only the pixel shader changed 0.07
// us more than loading it alone (docs/HARDWARE.md, "The GPU's cost of a draw").
static uint32_t loaded_vertex;
static uint32_t loaded_pixel;
static bool microcode_changed;
// The vertex shader set's instance group, or XSDK_FLOAT_CONSTANTS for one that isn't instanced.
static uint32_t instance_group = XSDK_FLOAT_CONSTANTS;

static uint32_t hiz_control(uint32_t depth_control);

void xsdk_gpu_forget_shaders(void)
{
	loaded_vertex = 0;
	loaded_pixel = 0;
}

void xsdk_gpu_microcode_changed(void)
{
	xsdk_gpu_forget_shaders();
	microcode_changed = true;
}

void xsdk_gpu_drop_stale_shaders(void)
{
	if (!microcode_changed || xsdk_gpu_recording())
		return;
	microcode_changed = false;
	xsdk_gpu_forget_shaders();
	GpuPackets packets = gpu_reserve_packets(INVALIDATE_DWORDS);
	gpu_put_type3(&packets, PM4_INVALIDATE_STATE, 1);
	gpu_put(&packets, INVALIDATE_SHADERS);
	gpu_packets_done(&packets);
}

// Xe_pUploadShader: the pixel shader first, then the vertex shader and the program registers (xe.c:1378-1401), each
// shader only if it isn't the one loaded, and nothing if neither changed.
void xsdk_gpu_set_shaders(const XsdkShader *vertex, const XsdkShader *pixel)
{
	assert(vertex->type == XSDK_SHADER_VERTEX && pixel->type == XSDK_SHADER_PIXEL);
	instance_group = vertex->instanced ? vertex->instance_constant : XSDK_FLOAT_CONSTANTS;
	if (vertex->address == loaded_vertex && pixel->address == loaded_pixel)
		return;
	xsdk_gpu_drop_stale_shaders();
	const bool load_vertex = vertex->address != loaded_vertex;
	const bool load_pixel = pixel->address != loaded_pixel;
	const bool writes_depth = (pixel->program_control & PS_EXPORT_DEPTH) != 0;
	const bool put_hiz = load_pixel && (writes_depth || pixel_writes_depth);
	pixel_writes_depth = writes_depth;
	// Every interpolant is at its centre, and centroids and centres halve the pixel rate (docs/HARDWARE.md).
	const uint32_t context_misc =
		((vertex->context_misc | pixel->context_misc) & ~(uint32_t)SAMPLE_CNTL_MASK) | SAMPLE_CNTL_CENTERS_ONLY;
	const uint32_t program[] = { vertex->program_control | pixel->program_control, context_misc,
		INTERPOLATE_ALL_AT_CENTERS & ~pixel->flat_interpolators };
	GpuPackets packets = gpu_reserve_packets((load_pixel ? IM_LOAD_DWORDS : 0) + (load_vertex ? IM_LOAD_DWORDS : 0) +
		PROGRAM_DWORDS + (put_hiz ? HIZ_CONTROL_DWORDS : 0));
	if (load_pixel)
		put_im_load(&packets, pixel);
	if (load_vertex)
		put_im_load(&packets, vertex);
	gpu_put_registers(&packets, SQ_PROGRAM_CNTL, program, 3);
	if (put_hiz)
		gpu_put_register(&packets, RB_HIZCONTROL, hiz_control(depth_control_set));
	gpu_packets_done(&packets);
	loaded_vertex = vertex->address;
	loaded_pixel = pixel->address;
}

// The streams' vertex fetch constants, 95 down, kept so each write can send its whole group.
static uint32_t vertex_groups[STREAM_GROUPS][FETCH_GROUP_DWORDS];

void xsdk_gpu_set_vertices(uint32_t stream, uint32_t address, uint32_t size_bytes)
{
	assert(stream < XSDK_VERTEX_STREAMS);
	const uint32_t constant = VERTEX_FETCH_CONSTANT - stream;
	const uint32_t group_index = constant / FETCHES_PER_GROUP;
	uint32_t *const group = vertex_groups[LAST_GROUP - group_index];
	const uint32_t slot = constant % FETCHES_PER_GROUP * VERTEX_FETCH_DWORDS;
	const uint32_t base = address | VERTEX_FETCH_TYPE;
	const uint32_t size = VERTEX_FETCH_8IN32 | size_bytes / 4 << VERTEX_FETCH_SIZE_SHIFT;
	const uint32_t flush_fetch[] = { 0, 0, 0 };
	GpuPackets packets = gpu_reserve_packets(VERTICES_DWORDS);
	// libxenon flushes the fetch constants it set (xe.c:1146).
	// Written alone, a fetch constant breaks drawing (docs/HARDWARE.md, "Fetch constants go in whole groups"). The
	// group's others are as kept; this one is kept after it's written, so nothing just stored is read back.
	gpu_put_type0(&packets, SHADER_CONSTANT_FETCH_00_0 + group_index * FETCH_GROUP_DWORDS, FETCH_GROUP_DWORDS);
	for (uint32_t i = 0; i < FETCH_GROUP_DWORDS; i++)
		gpu_put(&packets, i == slot ? base : i == slot + 1 ? size : group[i]);
	gpu_put_registers(&packets, SHADER_CONSTANT_FLUSH_FETCH_0, flush_fetch, 3);
	gpu_packets_done(&packets);
	group[slot] = base;
	group[slot + 1] = size;
}

// Both caches, as Xe_SetTexture invalidates them (xe.c:1748); once per write, not every draw, as libxenon's unlock
// invalidates (xe.c:750-761).
void xsdk_gpu_invalidate(uint32_t address, uint32_t size_bytes)
{
	GpuPackets packets = gpu_reserve_packets(GPU_COHERENCY_DWORDS);
	xsdk_gpu_put_coherency(&packets, COHER_VERTEX_CACHE | COHER_TEXTURE_CACHE, address, size_bytes);
	gpu_packets_done(&packets);
}

// Xe_SetTexture's fetch constant, as a whole group (xe.c:1748), without the fetch constant flush libxenon writes after
// it: textures changed every draw came out right without it, and it cost the GPU 0.03 us a change (docs/HARDWARE.md,
// "The GPU's cost of a draw").
void xsdk_gpu_set_texture(uint32_t slot, const XsdkTexture *texture, const XsdkSamplerState *sampler)
{
	assert(slot < TEXTURE_SLOTS);
	GpuPackets packets = gpu_reserve_packets(TEXTURE_DWORDS);
	gpu_put_type0(&packets, SHADER_CONSTANT_FETCH_00_0 + slot * FETCH_GROUP_DWORDS, FETCH_GROUP_DWORDS);
	for (uint32_t i = 0; i < FETCH_GROUP_DWORDS; i++)
		gpu_put(&packets,
			i == TEXTURE_LEVELS_DWORD ? xsdk_texture_levels(texture->fetch[i], sampler->fetch[i])
									  : texture->fetch[i] | sampler->fetch[i]);
	gpu_packets_done(&packets);
}

// Xe_DrawPrimitive, with DRAW_INDX_2 as the resolve uses it (xe.c:1943-1957).
void xsdk_gpu_draw(uint32_t primitive_type, uint32_t vertex_count)
{
	assert(!target_undone || xsdk_gpu_recording());
	GpuPackets packets = gpu_reserve_packets(DRAW_DWORDS);
	gpu_put(&packets, xsdk_gpu_type3(PM4_DRAW_INDX_2, 1) | draw_predicate);
	gpu_put(&packets, primitive_type | AUTO_INDEX | vertex_count << VERTEX_COUNT_SHIFT);
	gpu_packets_done(&packets);
}

void xsdk_gpu_predicate_draws(bool predicated)
{
	draw_predicate = predicated;
}

static uint32_t stencil_ref_mask(uint8_t reference, uint8_t read_mask, uint8_t write_mask)
{
	return reference | (uint32_t)read_mask << STENCILMASK_SHIFT | (uint32_t)write_mask << STENCILWRITEMASK_SHIFT;
}

// Back faces take the _bf fields and RB_STENCILREFMASK_BF with backface_enable set, as Xenia reads them
// (xenia:src/xenia/gpu/vulkan/vulkan_pipeline_cache.cc:650-668, vulkan_command_processor.cc:3266-3285).
static uint32_t back_face_control(const XsdkStencilFace *back)
{
	assert(back->compare <= XSDK_COMPARE_ALWAYS);
	return BACKFACE_ENABLE | back->compare << STENCILFUNC_BF_SHIFT | back->fail << STENCILFAIL_BF_SHIFT |
		back->pass << STENCILZPASS_BF_SHIFT | back->depth_fail << STENCILZFAIL_BF_SHIFT;
}

void xsdk_gpu_depth_stencil_state(XsdkDepthStencilState *state, const XsdkDepthStencil *setting)
{
	assert(setting->depth_compare <= XSDK_COMPARE_ALWAYS && setting->stencil_compare <= XSDK_COMPARE_ALWAYS);
	const XsdkStencilFace *const back = &setting->back;
	state->depth_control = (setting->stencil_test ? STENCIL_ENABLE : 0) | (setting->depth_test ? Z_ENABLE : 0) |
		(setting->depth_write ? Z_WRITE_ENABLE : 0) | setting->depth_compare << ZFUNC_SHIFT |
		setting->stencil_compare << STENCILFUNC_SHIFT | setting->stencil_fail << STENCILFAIL_SHIFT |
		setting->stencil_pass << STENCILZPASS_SHIFT | setting->stencil_depth_fail << STENCILZFAIL_SHIFT |
		(setting->two_sided ? back_face_control(back) : 0);
	state->stencil_ref_mask =
		stencil_ref_mask(setting->stencil_reference, setting->stencil_read_mask, setting->stencil_write_mask);
	state->stencil_ref_mask_back = setting->two_sided
		? stencil_ref_mask(back->reference, back->read_mask, back->write_mask)
		: state->stencil_ref_mask;
}

// What the hierarchical buffer can do for this setting; a depth write it can't follow drops it (docs/HARDWARE.md).
static uint32_t hiz_control(uint32_t depth_control)
{
	const uint32_t compare = depth_control >> ZFUNC_SHIFT & COMPARE_MASK;
	// Less-than's never pass a pixel farther than the buffer holds, nor greater-than's, the even ones, a nearer one.
	const bool follows =
		(depth_control & Z_ENABLE) && (hiz_greater ? (compare & 1) == 0 : compare < XSDK_COMPARE_GREATER);
	const bool writes = depth_control & Z_WRITE_ENABLE;
	if (writes && !follows)
		hiz_kept = false;
	// The buffer tests and writes a polygon's depth, not the one a pixel shader writes (docs/HARDWARE.md).
	if (!hiz_kept || !follows || pixel_writes_depth)
		return 0;
	// A pixel the buffer rejects skips the stencil test, and with it the fail operations.
	const bool stencil_kept = !(depth_control & STENCIL_ENABLE) || !(depth_control & STENCIL_FAIL_OPS);
	return (hiz_greater ? HIZ_GREATER : 0) | (writes ? HIZ_WRITE_ENABLE : 0) | (stencil_kept ? HIZ_ENABLE : 0);
}

// With backface_enable clear, the front face's stencil setting serves both faces, as D3D's one-sided stencil does;
// the back's register then holds the front's too.
void xsdk_gpu_set_depth_stencil(const XsdkDepthStencilState *state)
{
	depth_control_set = state->depth_control;
	const uint32_t ref_masks[] = { state->stencil_ref_mask_back, state->stencil_ref_mask };
	GpuPackets packets = gpu_reserve_packets(DEPTH_STENCIL_DWORDS);
	gpu_put_register(&packets, RB_DEPTHCONTROL, state->depth_control);
	gpu_put_register(&packets, RB_HIZCONTROL, hiz_control(state->depth_control));
	gpu_put_registers(&packets, RB_STENCILREFMASK_BF, ref_masks, 2);
	gpu_packets_done(&packets);
}

void xsdk_gpu_blend_state(XsdkBlendState *state, const XsdkBlend *setting)
{
	assert(setting->color_op <= XSDK_BLEND_OP_REVERSE_SUBTRACT && setting->alpha_op <= XSDK_BLEND_OP_REVERSE_SUBTRACT);
	state->blend_control = setting->color_source | setting->color_op << COLOR_COMB_FCN_SHIFT |
		setting->color_dest << COLOR_DESTBLEND_SHIFT | setting->alpha_source << ALPHA_SRCBLEND_SHIFT |
		setting->alpha_op << ALPHA_COMB_FCN_SHIFT | setting->alpha_dest << ALPHA_DESTBLEND_SHIFT;
	state->color_mask = setting->write_mask & XSDK_WRITE_ALL;
	state->color_control = setting->alpha_to_coverage
		? (COLOR_CONTROL & ~ALPHA_TO_MASK_OFFSETS) | ALPHA_TO_MASK_ENABLE | ALPHA_TO_MASK_SYMMETRIC
		: COLOR_CONTROL;
}

void xsdk_gpu_set_blend(const XsdkBlendState *state)
{
	const uint32_t controls[] = { state->blend_control, state->color_control };
	GpuPackets packets = gpu_reserve_packets(BLEND_DWORDS);
	gpu_put_registers(&packets, RB_BLENDCONTROL0, controls, 2);
	gpu_put_register(&packets, RB_COLOR_MASK, state->color_mask);
	gpu_packets_done(&packets);
}

void xsdk_gpu_set_blends(const XsdkBlendState *states, uint32_t count)
{
	assert(count >= 1 && count <= XSDK_COLOR_TARGETS);
	uint32_t controls[XSDK_COLOR_TARGETS - 1];
	uint32_t color_mask = states[0].color_mask;
	for (uint32_t i = 1; i < count; i++) {
		controls[i - 1] = states[i].blend_control;
		color_mask |= states[i].color_mask << COLOR_MASK_BITS * i;
	}
	// One RB_COLORCONTROL for every target, alpha to mask taking oC0's alpha, by Xenia's reading
	// (xenia:src/xenia/gpu/dxbc_shader_translator_om.cc:1858-1863).
	const uint32_t first[] = { states[0].blend_control, states[0].color_control };
	GpuPackets packets = gpu_reserve_packets(BLEND_DWORDS + (count > 1 ? count : 0));
	gpu_put_registers(&packets, RB_BLENDCONTROL0, first, 2);
	if (count > 1)
		gpu_put_registers(&packets, RB_BLENDCONTROL1, controls, count - 1);
	gpu_put_register(&packets, RB_COLOR_MASK, color_mask);
	gpu_packets_done(&packets);
}

void xsdk_gpu_set_blend_constants(const float rgba[4])
{
	const uint32_t constants[] = { float_bits(rgba[0]), float_bits(rgba[1]), float_bits(rgba[2]), float_bits(rgba[3]) };
	GpuPackets packets = gpu_reserve_packets(BLEND_CONSTANT_DWORDS);
	gpu_put_registers(&packets, RB_BLEND_RED, constants, 4);
	gpu_packets_done(&packets);
}

// Both faces take the fill's polygon type; Xenia reads them so
// (xenia:src/xenia/gpu/vulkan/vulkan_pipeline_cache.cc:590-623).
static uint32_t fill_control(uint32_t fill)
{
	assert(fill <= XSDK_FILL_POINTS);
	if (fill == XSDK_FILL_SOLID)
		return 0;
	const uint32_t type = fill == XSDK_FILL_WIREFRAME ? POLYGON_TYPE_LINES : POLYGON_TYPE_POINTS;
	return POLY_MODE_DUAL | type << POLYMODE_FRONT_PTYPE_SHIFT | type << POLYMODE_BACK_PTYPE_SHIFT;
}

void xsdk_gpu_raster_state(XsdkRasterState *state, const XsdkRaster *setting)
{
	const bool biased = setting->depth_bias != 0.0f || setting->depth_bias_slope != 0.0f;
	state->mode_control = VTX_WINDOW_OFFSET_ENABLE | (setting->front_clockwise ? FACE_CLOCKWISE : 0) |
		(setting->cull == XSDK_CULL_FRONT ? CULL_FRONT : 0) | (setting->cull == XSDK_CULL_BACK ? CULL_BACK : 0) |
		(biased ? POLY_OFFSET_FRONT_ENABLE | POLY_OFFSET_BACK_ENABLE : 0) | fill_control(setting->fill);
	const uint32_t scale = float_bits(setting->depth_bias_slope * SUBPIXELS_PER_PIXEL);
	const uint32_t offset = float_bits(setting->depth_bias);
	state->polygon_offset[0] = scale;
	state->polygon_offset[1] = offset;
	state->polygon_offset[2] = scale;
	state->polygon_offset[3] = offset;
	state->clip_control = setting->depth_clamp ? CLIP_DISABLE : 0;
}

void xsdk_gpu_forget_clip_control(void)
{
	clip_control_stale = true;
}

// PA_CL_CLIP_CNTL, the register before PA_SU_SC_MODE_CNTL, goes in its packet only when it changes, costing nothing
// more otherwise.
void xsdk_gpu_set_raster(const XsdkRasterState *state)
{
	const uint32_t clip = (clip_control & ~(uint32_t)CLIP_DISABLE) | state->clip_control;
	const bool put_clip = clip != clip_control || clip_control_stale;
	const uint32_t clip_and_mode[] = { clip, state->mode_control | msaa_enable() };
	GpuPackets packets = gpu_reserve_packets(RASTER_DWORDS + (put_clip ? RASTER_CLIP_DWORDS : 0));
	if (put_clip)
		gpu_put_registers(&packets, PA_CL_CLIP_CNTL, clip_and_mode, 2);
	else
		gpu_put_register(&packets, PA_SU_SC_MODE_CNTL, clip_and_mode[1]);
	gpu_put_registers(&packets, PA_SU_POLY_OFFSET_FRONT_SCALE, state->polygon_offset, 4);
	gpu_packets_done(&packets);
	clip_control = clip;
	clip_control_stale = false;
}

// The window offset stays 0: target pixels, bottom right exclusive (xenia:src/xenia/gpu/draw_util.cc:559-607).
void xsdk_gpu_set_scissor(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
	const uint32_t scissor[] = { x | y << SCISSOR_Y_SHIFT, (x + width) | (y + height) << SCISSOR_Y_SHIFT };
	GpuPackets packets = gpu_reserve_packets(SCISSOR_DWORDS);
	gpu_put_registers(&packets, PA_SC_WINDOW_SCISSOR_TL, scissor, 2);
	gpu_packets_done(&packets);
}

// The scale and offset xsdk_gpu_set_target writes for the whole target, moved to the rectangle.
void xsdk_gpu_set_viewport(float x, float y, float width, float height, float min_depth, float max_depth)
{
	const uint32_t viewport[] = { float_bits(width / 2.0f), float_bits(x + width / 2.0f), float_bits(-height / 2.0f),
		float_bits(y + height / 2.0f), float_bits(max_depth - min_depth), float_bits(min_depth) };
	GpuPackets packets = gpu_reserve_packets(VIEWPORT_DWORDS);
	gpu_put_registers(&packets, PA_CL_VPORT_XSCALE, viewport, 6);
	gpu_packets_done(&packets);
	viewport_width = width;
	viewport_height = height;
}

void xsdk_gpu_viewport_size(float *width, float *height)
{
	*width = viewport_width;
	*height = viewport_height;
}

// PA_CL_CLIP_CNTL's ucp_ena bits beside the clip space xsdk_gpu_set_target sets and the raster state's clip_disable
// (xenia:src/xenia/gpu/registers.h:534-562).
void xsdk_gpu_set_clip_planes(uint32_t mask, const float planes[][4])
{
	assert(mask < 1u << XSDK_CLIP_PLANES);
	uint32_t values[XSDK_CLIP_PLANES * 4] = { 0 };
	for (uint32_t i = 0; mask && i < XSDK_CLIP_PLANES * 4; i++)
		values[i] = mask & 1u << i / 4 ? float_bits(planes[i / 4][i % 4]) : 0;
	clip_control = (clip_control & CLIP_DISABLE) | CLIP_D3D_SPACE | mask;
	clip_control_stale = false;
	GpuPackets packets = gpu_reserve_packets(CLIP_CONTROL_DWORDS + (mask ? CLIP_PLANE_DWORDS : 0));
	gpu_put_register(&packets, PA_CL_CLIP_CNTL, clip_control);
	if (mask)
		gpu_put_registers(&packets, PA_CL_UCP_0_X, values, XSDK_CLIP_PLANES * 4);
	gpu_packets_done(&packets);
}

// Xe_pDrawIndexedPrimitive (xe.c:191-200).
void xsdk_gpu_draw_indexed(uint32_t primitive_type, uint32_t index_address, uint32_t index_count, bool indices_32_bit)
{
	assert(index_count && index_count <= MAX_INDICES && (index_address & (indices_32_bit ? 3u : 1u)) == 0);
	assert(!target_undone || xsdk_gpu_recording());
	GpuPackets packets = gpu_reserve_packets(DRAW_INDEXED_DWORDS);
	gpu_put(&packets, xsdk_gpu_type3(PM4_DRAW_INDX, 4) | draw_predicate);
	gpu_put(&packets, 0);
	gpu_put(
		&packets, primitive_type | index_count << VERTEX_COUNT_SHIFT | (uint32_t)indices_32_bit << INDEX_32_BIT_SHIFT);
	gpu_put(&packets, index_address);
	gpu_put(&packets, (index_count | DMA_SWAP_8IN16) << indices_32_bit);
	gpu_packets_done(&packets);
}

static uint32_t min_u32(uint32_t a, uint32_t b)
{
	return a < b ? a : b;
}

// A list's instances share a packet; a strip's or a fan's would join each to the next.
static bool is_list(uint32_t primitive_type)
{
	return primitive_type == XSDK_PRIMITIVE_POINT_LIST || primitive_type == XSDK_PRIMITIVE_LINE_LIST ||
		primitive_type == XSDK_PRIMITIVE_TRIANGLE_LIST;
}

// The group: 1/S, 0.5/S or 0 for a power of two, S, and the piece's first instance, 1/S worked out on the CPU, as the
// console drew it (docs/HARDWARE.md, "Instancing on the console, milestone 47 step 1"). Written between draws, it takes
// effect on the next (docs/HARDWARE.md, "Instances and long strips, vulkan4xenon milestone 24").
static void put_instance_group(uint32_t step, uint32_t first_instance)
{
	const bool power = (step & (step - 1)) == 0;
	const float group[4] = { (float)(1.0 / step), power ? 0.0f : (float)(0.5 / step), (float)step,
		(float)first_instance };
	xsdk_gpu_set_vertex_constants(instance_group, group, 1);
}

void xsdk_gpu_draw_instanced(
	uint32_t primitive_type, uint32_t vertex_count, uint32_t first_instance, uint32_t instance_count)
{
	assert(instance_group < XSDK_FLOAT_CONSTANTS && vertex_count && vertex_count <= MAX_INDICES);
	assert(primitive_type != XSDK_PRIMITIVE_LINE_LIST || vertex_count % 2 == 0);
	assert(primitive_type != XSDK_PRIMITIVE_TRIANGLE_LIST || vertex_count % 3 == 0);
	const uint32_t per_piece = is_list(primitive_type) ? MAX_INDICES / vertex_count : 1;
	for (uint32_t done = 0; done < instance_count; done += per_piece) {
		put_instance_group(vertex_count, first_instance + done);
		xsdk_gpu_draw(primitive_type, min_u32(instance_count - done, per_piece) * vertex_count);
	}
}

// The step, the power of two above the mesh's largest index, and as many copies as one packet and 24-bit indices
// hold (xenia:src/xenia/gpu/registers.h:327; xenos.h:38-42), or copies if that's fewer and not 0.
static XsdkRepeatedIndices plan_copies(const uint32_t *indices, uint32_t index_count, uint32_t copies)
{
	assert(index_count && index_count <= MAX_INDICES);
	uint32_t largest = 0;
	for (uint32_t i = 0; i < index_count; i++)
		largest = indices[i] > largest ? indices[i] : largest;
	assert(largest <= MAX_VERTEX_INDEX);
	uint32_t step = 1;
	while (step <= largest)
		step <<= 1;
	const uint32_t most = min_u32(MAX_INDICES / index_count, (MAX_VERTEX_INDEX - largest) / step + 1);
	const uint32_t count = copies ? min_u32(copies, most) : most;
	return (XsdkRepeatedIndices){ .index_count = index_count,
		.step = step,
		.copies = count,
		.indices_32_bit = (count - 1) * step + largest > MAX_16_BIT_INDEX };
}

uint32_t xsdk_gpu_repeated_index_bytes(const uint32_t *indices, uint32_t index_count, uint32_t copies)
{
	const XsdkRepeatedIndices r = plan_copies(indices, index_count, copies);
	const uint32_t total = r.copies * index_count;
	return r.indices_32_bit ? total * 4 : (total + 1) / 2 * 4;
}

// Big-endian, as xsdk_gpu_draw_indexed reads them: 16-bit ones two to a dword, the first in its high half.
void xsdk_gpu_repeat_indices(XsdkRepeatedIndices *repeated, volatile uint32_t *memory, const uint32_t *indices,
	uint32_t index_count, uint32_t copies)
{
	*repeated = plan_copies(indices, index_count, copies);
	repeated->address = xsdk_gpu_address(memory);
	const uint32_t total = repeated->copies * index_count;
	uint32_t pair = 0;
	for (uint32_t n = 0; n < total; n++) {
		const uint32_t value = indices[n % index_count] + n / index_count * repeated->step;
		if (repeated->indices_32_bit)
			memory[n] = value;
		else if (n % 2)
			memory[n / 2] = pair | value;
		else
			pair = value << 16;
	}
	if (!repeated->indices_32_bit && total % 2)
		memory[total / 2] = pair;
	__asm__ volatile("sync" ::: "memory");
}

void xsdk_gpu_draw_indexed_instanced(
	uint32_t primitive_type, const XsdkRepeatedIndices *repeated, uint32_t first_instance, uint32_t instance_count)
{
	assert(instance_group < XSDK_FLOAT_CONSTANTS && repeated->copies);
	const uint32_t per_piece = is_list(primitive_type) ? repeated->copies : 1;
	for (uint32_t done = 0; done < instance_count; done += per_piece) {
		put_instance_group(repeated->step, first_instance + done);
		xsdk_gpu_draw_indexed(primitive_type, repeated->address,
			min_u32(instance_count - done, per_piece) * repeated->index_count, repeated->indices_32_bit);
	}
}

// D3D's (xenia:src/xenia/gpu/registers.h:516), as tests/probe_occlusion.c ran it on the console (docs/HARDWARE.md).
void xsdk_gpu_begin_visibility(uint32_t id)
{
	// A tiled pass's bands would each write the query's bit, the last band's standing.
	assert(id < XSDK_VISIBILITY_IDS && !xsdk_gpu_tiling());
	GpuPackets packets = gpu_reserve_packets(VISIBILITY_BEGIN_DWORDS);
	gpu_put_register(&packets, PA_SC_VIZ_QUERY, VIZ_QUERY_ENA | id << VIZ_QUERY_ID_SHIFT);
	gpu_put_type3(&packets, PM4_VIZ_QUERY, 1);
	gpu_put(&packets, id);
	gpu_packets_done(&packets);
}

void xsdk_gpu_end_visibility(uint32_t id, uint32_t address)
{
	assert(id < XSDK_VISIBILITY_IDS && address % 4 == 0 && !xsdk_gpu_tiling());
	GpuPackets packets = gpu_reserve_packets(VISIBILITY_END_DWORDS);
	gpu_put_type3(&packets, PM4_VIZ_QUERY, 1);
	gpu_put(&packets, id | VIZ_QUERY_END);
	gpu_put_register(&packets, PA_SC_VIZ_QUERY, 0);
	gpu_put_register(&packets, WAIT_UNTIL, WAIT_3D_IDLE_CLEAN);
	gpu_put_type3(&packets, PM4_REG_TO_MEM, 2);
	gpu_put(&packets, id < VISIBILITY_IDS_PER_WORD ? PA_SC_VIZ_QUERY_STATUS_0 : PA_SC_VIZ_QUERY_STATUS_1);
	gpu_put(&packets, address | SWAP_8IN32);
	gpu_packets_done(&packets);
}
