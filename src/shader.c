// The loader and patcher below come from libxenon:drivers/xenos/xe.c and xe.h, rewritten for the SDK.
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

#include "xsdk/shader.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "gpu_private.h"
#include "microcode_private.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/xsc.h"

// Container dwords: the header's magic, microcode base, constant table and record offset (xe.h:111-121, xe.c:614-629;
// XenosRecomp:XenosRecomp/shader.h:96-107).
enum {
	HEADER_MAGIC = 0,
	HEADER_MICROCODE_BASE = 1,
	HEADER_CONSTANT_TABLE = 4,
	HEADER_RECORD_OFFSET = 6,
	HEADER_DWORDS = 9,
	MAGIC_MASK = 0xFFFFFF00,
	MAGIC = 0x102A1100,
	MAGIC_VERTEX = 1,
};

// The constant table: its size, then its header, from which its count's and its constants' offsets count; a constant's
// name offset, its register set and index, its register count, and its type's offset; a type's class and type, rows
// and columns, then elements (XenosRecomp:XenosRecomp/constant_table.h:41-88).
enum {
	TABLE_SIZE_BYTES = 4,
	TABLE_COUNT = 3,
	TABLE_CONSTANTS = 4,
	TABLE_HEADER_BYTES = 7 * 4,
	CONSTANT_NAME = 0,
	CONSTANT_REGISTER = 1,
	CONSTANT_COUNT = 2,
	CONSTANT_TYPE = 3,
	CONSTANT_BYTES = 5 * 4,
	REGISTER_INDEX_MASK = 0xFFFF,
	REGISTER_SET_SHIFT = 16,
	TYPE_SHAPE = 1,
	TYPE_ELEMENTS = 2,
	TYPE_BYTES = 4 * 4,
	HALF_SHIFT = 16,
	HALF_MASK = 0xFFFF,
};

// xost names its instance group so (xenos-toolchain/docs/xsc.md, "Interface conventions").
static const char instance_name[] = "_instance";

// Shader record dwords, then a vertex shader's skip count, fetch count and patch table (xe.h:123-129, xe.c:808-814).
// Interpolator records follow a pixel shader's outputs and a vertex shader's patch table, as many as the record's
// interpolator info counts (XenosRecomp:XenosRecomp/shader.h:29-37, 72-78, 89-94); xost puts a vertex shader's export
// slots after them, up to the microcode (xsc_container.c).
enum {
	RECORD_MICROCODE_OFFSET = 0,
	RECORD_MICROCODE_BYTES = 1,
	RECORD_PROGRAM_CONTROL = 2,
	RECORD_CONTEXT_MISC = 3,
	PIXEL_RECORD_DWORDS = 4,
	RECORD_INTERPOLATOR_INFO = 5,
	INTERPOLATOR_COUNT_SHIFT = 5,
	INTERPOLATOR_COUNT_MASK = 0x1F,
	// An interpolator record's register, and xost's bit for a flat input (src/xsc_private.h, XSC_INTERPOLATOR_FLAT).
	INTERPOLATOR_REGISTER_SHIFT = 8,
	INTERPOLATOR_REGISTER_MASK = 0xF,
	INTERPOLATOR_FLAT = 1 << 30,
	RECORD_SKIP = 6,
	RECORD_FETCH_COUNT = 7,
	PIXEL_INTERPOLATORS = 8,
	VERTEX_RECORD_DWORDS = 8,
	SLOT_DWORDS = 3,
	EXPORT_SLOT_MASK = 0xFFF,
	// SQ_PROGRAM_CNTL's vs_export_count, the interpolators less 1 (xenia:src/xenia/gpu/registers.h:142-143).
	EXPORT_COUNT_SHIFT = 20,
	EXPORT_COUNT_MASK = 0xF << EXPORT_COUNT_SHIFT,
};

// Vertex fetch fields (xenia:src/xenia/gpu/ucode.h:745-777) and a patch record's (xe.c:821-823).
enum {
	FETCH_CONSTANT_INDEX_SHIFT = 20,
	FETCH_CONSTANT_SELECT_SHIFT = 25,
	FETCH_CONSTANT_MASK = 0x7F << FETCH_CONSTANT_INDEX_SHIFT,
	FETCH_PREFETCH_MASK = 0x38000000,
	// The component of its register a fetch takes its index from: an instanced shader's t.x, the vertex, or t.y, the
	// instance (xenia:src/xenia/gpu/ucode.h:758; xenos-toolchain/docs/xsc.md, "Interface conventions").
	FETCH_SOURCE_SWIZZLE_SHIFT = 30,
	FETCH_SOURCE_SWIZZLE_MASK = 3u << FETCH_SOURCE_SWIZZLE_SHIFT,
	FETCH_SWIZZLE_MASK = 0xFFF,
	FETCH_SIGNED = 1 << 12,
	FETCH_INTEGER = 1 << 13,
	// Clear for D3D's signed mapping, -1 clamped (xenia:src/xenia/gpu/xenos.h:761-767).
	FETCH_NO_ZERO = 1 << 14,
	FETCH_FORMAT_SHIFT = 16,
	FETCH_FORMAT_MASK = 0x3F << FETCH_FORMAT_SHIFT,
	FETCH_MINI = 1 << 30,
	FETCH_STRIDE_MASK = 0xFF,
	FETCH_OFFSET_SHIFT = 8,
	FETCH_OFFSET_MASK = 0x7FFFFF00,
	PATCH_SLOT_MASK = 0xFFF,
	PATCH_USAGE_SHIFT = 12,
	PATCH_INDEX_SHIFT = 16,
	PATCH_FIELD_MASK = 0xF,
	// Stream 0's vertex fetch constant, as the GPU layer binds it; vertex fetch constants go in threes.
	STREAM_0_FETCH_CONSTANT = 95,
	FETCHES_PER_GROUP = 3,
	// A fetch's destination swizzle: 3 bits a component, x to w, then 0 and 1 (xenia:src/xenia/gpu/ucode.h:677-688).
	SWIZZLE_BITS = 3,
	SWIZZLE_SOURCE_MASK = 7,
	SWIZZLE_W = 3,
	SWIZZLE_ZERO = 4,
	SWIZZLE_ONE = 5,
};

// Control flow instructions, two in three dwords at the microcode's start (xenia:src/xenia/gpu/ucode.h:520-528), and an
// exec's address, count and sequence, two bits an instruction, the low one set for a fetch (ucode.h:239-259).
enum {
	CF_OPCODE_SHIFT = 12,
	CF_OPCODE_MASK = 0xF,
	EXEC_ADDRESS_MASK = 0xFFF,
	EXEC_COUNT_SHIFT = 12,
	EXEC_COUNT_MASK = 0x7,
	EXEC_SEQUENCE_SHIFT = 16,
	// kExec to kCondExecPredEnd, and kCondExecPredClean and its end (ucode.h:96-162).
	CF_EXEC_FIRST = 1,
	CF_EXEC_LAST = 6,
	CF_EXEC_PRED_CLEAN = 13,
	CF_EXEC_PRED_CLEAN_END = 14,
	// A fetch's opcode: the vertex fetch's, then the texture fetches naming a fetch constant, below setTexLOD and the
	// gradients' setters (ucode.h:532-674).
	FETCH_OPCODE_MASK = 0x1F,
	FETCH_OPCODE_VERTEX = 0,
	FETCH_OPCODE_SET_LOD = 24,
	// A texture fetch's constant, 0 to 31 (ucode.h:849).
	TEXTURE_CONSTANT_MASK = 0x1F << FETCH_CONSTANT_INDEX_SHIFT,
	TEXTURE_SLOTS = 32,
};

typedef struct {
	uint8_t format;
	uint8_t components;
	bool is_signed;
	bool normalized;
} VertexFormatInfo;

// VertexFormat values and component counts (xenia:src/xenia/gpu/xenos.h:602-646).
static const VertexFormatInfo vertex_formats[XSDK_VERTEX_FORMATS] = {
	[XSDK_VERTEX_FLOAT1] = { 36, 1, false, false },
	[XSDK_VERTEX_FLOAT2] = { 37, 2, false, false },
	[XSDK_VERTEX_FLOAT3] = { 57, 3, false, false },
	[XSDK_VERTEX_FLOAT4] = { 38, 4, false, false },
	[XSDK_VERTEX_HALF2] = { 31, 2, false, false },
	[XSDK_VERTEX_HALF4] = { 32, 4, false, false },
	[XSDK_VERTEX_UBYTE4N] = { 6, 4, false, true },
	[XSDK_VERTEX_BYTE4N] = { 6, 4, true, true },
	[XSDK_VERTEX_UBYTE4] = { 6, 4, false, false },
	[XSDK_VERTEX_BYTE4] = { 6, 4, true, false },
	[XSDK_VERTEX_USHORT2N] = { 25, 2, false, true },
	[XSDK_VERTEX_SHORT2N] = { 25, 2, true, true },
	[XSDK_VERTEX_USHORT2] = { 25, 2, false, false },
	[XSDK_VERTEX_SHORT2] = { 25, 2, true, false },
	[XSDK_VERTEX_USHORT4N] = { 26, 4, false, true },
	[XSDK_VERTEX_SHORT4N] = { 26, 4, true, true },
	[XSDK_VERTEX_USHORT4] = { 26, 4, false, false },
	[XSDK_VERTEX_SHORT4] = { 26, 4, true, false },
};

static NTSTATUS reject(const char *why)
{
	xsdk_log_write("shader: %s", why);
	return STATUS_INVALID_PARAMETER;
}

static const XsdkVertexElement *find_element(
	const XsdkVertexElement *elements, uint32_t element_count, uint32_t usage, uint32_t usage_index)
{
	for (uint32_t i = 0; i < element_count; i++) {
		if (elements[i].usage == usage && elements[i].usage_index == usage_index)
			return &elements[i];
	}
	return NULL;
}

// The container's constant table and the bytes from it to the container's end; NULL without one, as in libxenon's
// containers, or one whose entries run past the container.
static const uint32_t *find_table(const uint32_t *container, uint32_t size_bytes, uint32_t *room)
{
	const uint32_t at = container[HEADER_CONSTANT_TABLE];
	if (!at || at % 4 || at > size_bytes - TABLE_SIZE_BYTES - TABLE_HEADER_BYTES)
		return NULL;
	const uint32_t *const table = &container[(at + TABLE_SIZE_BYTES) / 4];
	*room = size_bytes - at - TABLE_SIZE_BYTES;
	const uint32_t first = table[TABLE_CONSTANTS];
	if (first % 4 || first > *room || table[TABLE_COUNT] > (*room - first) / CONSTANT_BYTES)
		return NULL;
	return table;
}

static bool find_constant(
	const uint32_t *table, uint32_t room, const char *name, uint32_t set, XsdkShaderConstant *constant)
{
	const size_t length = strlen(name) + 1;
	for (uint32_t i = 0; table && i < table[TABLE_COUNT]; i++) {
		const uint32_t *const c = &table[(table[TABLE_CONSTANTS] + i * CONSTANT_BYTES) / 4];
		const uint32_t type = c[CONSTANT_TYPE];
		if (c[CONSTANT_REGISTER] >> REGISTER_SET_SHIFT != set || length > room || c[CONSTANT_NAME] > room - length ||
			memcmp((const char *)table + c[CONSTANT_NAME], name, length) || type % 4 || type > room - TYPE_BYTES)
			continue;
		const uint32_t *const t = &table[type / 4];
		*constant = (XsdkShaderConstant){ .index = c[CONSTANT_REGISTER] & REGISTER_INDEX_MASK,
			.count = c[CONSTANT_COUNT] >> HALF_SHIFT,
			.rows = t[TYPE_SHAPE] >> HALF_SHIFT,
			.columns = t[TYPE_SHAPE] & HALF_MASK,
			.elements = t[TYPE_ELEMENTS] >> HALF_SHIFT };
		return true;
	}
	return false;
}

bool xsdk_shader_constant(const XsdkShader *shader, const char *name, uint32_t set, XsdkShaderConstant *constant)
{
	return find_constant(shader->table, shader->table_bytes, name, set, constant);
}

static uint32_t flat_interpolators(const uint32_t *records, uint32_t count)
{
	uint32_t flat = 0;
	for (uint32_t i = 0; i < count; i++) {
		if (records[i] & INTERPOLATOR_FLAT)
			flat |= 1u << (records[i] >> INTERPOLATOR_REGISTER_SHIFT & INTERPOLATOR_REGISTER_MASK);
	}
	return flat;
}

// Xe_LoadShaderFromMemory and Xe_InstantiateShader (xe.c:613-629, 935-947).
NTSTATUS xsdk_shader_load(XsdkShader *shader, const uint32_t *container, uint32_t size_bytes)
{
	const uint32_t container_dwords = size_bytes / 4;
	if (container_dwords < HEADER_DWORDS || (container[HEADER_MAGIC] & MAGIC_MASK) != MAGIC)
		return reject("not a shader container");
	const bool is_vertex = (container[HEADER_MAGIC] & ~MAGIC_MASK) == MAGIC_VERTEX;
	const uint32_t record_dword = container[HEADER_RECORD_OFFSET] / 4;
	if (record_dword + (is_vertex ? VERTEX_RECORD_DWORDS : PIXEL_RECORD_DWORDS) > container_dwords)
		return reject("shader record out of bounds");
	const uint32_t *record = &container[record_dword];
	const uint32_t microcode_offset = container[HEADER_MICROCODE_BASE] + record[RECORD_MICROCODE_OFFSET];
	const uint32_t microcode_bytes = record[RECORD_MICROCODE_BYTES];
	if (microcode_offset % 4 || microcode_bytes % (SLOT_DWORDS * 4) || microcode_offset > size_bytes ||
		microcode_bytes > size_bytes - microcode_offset)
		return reject("microcode out of bounds");
	uint32_t fetch_dword = 0;
	uint32_t fetch_count = 0;
	if (is_vertex) {
		fetch_dword = record_dword + VERTEX_RECORD_DWORDS + record[RECORD_SKIP] * 2;
		fetch_count = record[RECORD_FETCH_COUNT];
		if (fetch_dword + fetch_count > container_dwords)
			return reject("fetch patch records out of bounds");
	}
	const uint32_t interpolator_dword = is_vertex ? fetch_dword + fetch_count : record_dword + PIXEL_INTERPOLATORS;
	const uint32_t counted = record[RECORD_INTERPOLATOR_INFO] >> INTERPOLATOR_COUNT_SHIFT & INTERPOLATOR_COUNT_MASK;
	// Records past the container's end count as none.
	const uint32_t interpolator_count = interpolator_dword + counted <= container_dwords ? counted : 0;
	const uint32_t slot_dword = interpolator_dword + interpolator_count;
	const uint32_t slot_count = is_vertex && slot_dword < microcode_offset / 4 ? microcode_offset / 4 - slot_dword : 0;

	uint32_t table_bytes = 0;
	const uint32_t *const table = find_table(container, size_bytes, &table_bytes);
	XsdkShaderConstant group = { 0 };
	const bool instanced = is_vertex && find_constant(table, table_bytes, instance_name, XSDK_SHADER_FLOAT, &group) &&
		group.index < XSDK_FLOAT_CONSTANTS;
	volatile uint32_t *const microcode = xsdk_microcode_alloc(microcode_bytes);
	if (!microcode)
		return STATUS_NO_MEMORY;
	const uint32_t dword_count = microcode_bytes / 4;
	for (uint32_t i = 0; i < dword_count; i++)
		microcode[i] = container[microcode_offset / 4 + i];
	__asm__ volatile("sync" ::: "memory");
	*shader = (XsdkShader){
		.microcode = microcode,
		.address = xsdk_gpu_address(microcode),
		.dword_count = dword_count,
		.type = is_vertex ? XSDK_SHADER_VERTEX : XSDK_SHADER_PIXEL,
		.program_control = record[RECORD_PROGRAM_CONTROL],
		.context_misc = record[RECORD_CONTEXT_MISC],
		.fetches = fetch_count ? &container[fetch_dword] : NULL,
		.fetch_count = fetch_count,
		.interpolators = &container[interpolator_dword],
		.interpolator_count = interpolator_count,
		.flat_interpolators = is_vertex ? 0 : flat_interpolators(&container[interpolator_dword], interpolator_count),
		.export_slots = &container[slot_dword],
		.export_slot_count = slot_count,
		.source = &container[microcode_offset / 4],
		.table = table,
		.table_bytes = table_bytes,
		.instanced = instanced,
		.instance_constant = group.index,
	};
	return STATUS_SUCCESS;
}

// The fetch's swizzle with each of x to w the component the element picks for it, as the swizzle chooses among the
// fetched components (xenia:src/xenia/gpu/ucode.h:677-688); components the data lacks read as 0, and w as 1, as
// libxenon pads them (xe.c:900-916).
static uint32_t picked_swizzle(uint32_t swizzle, const XsdkVertexElement *element, uint32_t components)
{
	for (uint32_t component = 0; component < 4; component++) {
		const uint32_t shift = component * SWIZZLE_BITS;
		uint32_t source = swizzle >> shift & SWIZZLE_SOURCE_MASK;
		if (source > SWIZZLE_W)
			continue;
		const uint32_t own = source == SWIZZLE_W ? SWIZZLE_ONE : SWIZZLE_ZERO;
		if (element->components[source])
			source = element->components[source] - XSDK_COMPONENT_X;
		swizzle = (swizzle & ~(SWIZZLE_SOURCE_MASK << shift)) | (source >= components ? own : source) << shift;
	}
	return swizzle;
}

static bool picks_in_range(const XsdkVertexElement *element)
{
	for (uint32_t i = 0; i < 4; i++) {
		if (element->components[i] > XSDK_COMPONENT_W)
			return false;
	}
	return true;
}

// Xe_ShaderApplyVFetchPatches for one-dword prefetches, with each element's stream and format (xe.c:788-933).
static const XsdkVertexElement *fetched_element(
	const XsdkVertexElement *elements, uint32_t element_count, uint32_t patch)
{
	return find_element(elements, element_count, patch >> PATCH_USAGE_SHIFT & PATCH_FIELD_MASK,
		patch >> PATCH_INDEX_SHIFT & PATCH_FIELD_MASK);
}

static NTSTATUS check_vertex_layout(
	const XsdkShader *shader, const XsdkVertexElement *elements, uint32_t element_count, const uint32_t *stream_strides)
{
	for (uint32_t i = 0; i < shader->fetch_count; i++) {
		const uint32_t slot = shader->fetches[i] & PATCH_SLOT_MASK;
		const XsdkVertexElement *const element = fetched_element(elements, element_count, shader->fetches[i]);
		if (!element)
			return reject("the vertex layout lacks an input the shader fetches");
		if (element->format >= XSDK_VERTEX_FORMATS || element->stream >= XSDK_VERTEX_STREAMS ||
			!picks_in_range(element))
			return reject("vertex format, stream or component out of range");
		if (element->per_instance && !shader->instanced)
			return reject("an element at the instance's rate for a vertex shader that isn't instanced");
		const uint32_t stride_bytes = stream_strides[element->stream];
		if (stride_bytes % 4 || stride_bytes / 4 > FETCH_STRIDE_MASK)
			return reject("vertex stride not a whole number of dwords up to 255");
		if (element->offset_bytes % 4 || (slot + 1) * SLOT_DWORDS > shader->dword_count)
			return reject("vertex element or fetch slot out of range");
	}
	return STATUS_SUCCESS;
}

NTSTATUS xsdk_shader_set_vertex_layout(
	XsdkShader *shader, const XsdkVertexElement *elements, uint32_t element_count, const uint32_t *stream_strides)
{
	assert(shader->type == XSDK_SHADER_VERTEX);
	// All of it first, as the GPU may run the shader again after a layout that's refused.
	const NTSTATUS status = check_vertex_layout(shader, elements, element_count, stream_strides);
	if (!NT_SUCCESS(status))
		return status;
	for (uint32_t i = 0; i < shader->fetch_count; i++) {
		const uint32_t slot = shader->fetches[i] & PATCH_SLOT_MASK;
		const XsdkVertexElement *const element = fetched_element(elements, element_count, shader->fetches[i]);
		const uint32_t stride_bytes = stream_strides[element->stream];
		const VertexFormatInfo *const info = &vertex_formats[element->format];
		const uint32_t constant = STREAM_0_FETCH_CONSTANT - element->stream;
		const uint32_t *const source = &shader->source[slot * SLOT_DWORDS];
		volatile uint32_t *const fetch = &shader->microcode[slot * SLOT_DWORDS];
		const uint32_t instance_swizzle = element->per_instance ? FETCH_SOURCE_SWIZZLE_MASK : 0;
		fetch[0] = (source[0] & ~(FETCH_CONSTANT_MASK | FETCH_PREFETCH_MASK | instance_swizzle)) |
			constant / FETCHES_PER_GROUP << FETCH_CONSTANT_INDEX_SHIFT |
			constant % FETCHES_PER_GROUP << FETCH_CONSTANT_SELECT_SHIFT |
			(uint32_t)element->per_instance << FETCH_SOURCE_SWIZZLE_SHIFT;
		fetch[1] =
			(source[1] &
				~(FETCH_SWIZZLE_MASK | FETCH_SIGNED | FETCH_INTEGER | FETCH_NO_ZERO | FETCH_FORMAT_MASK | FETCH_MINI)) |
			picked_swizzle(source[1] & FETCH_SWIZZLE_MASK, element, info->components) |
			(uint32_t)info->is_signed * FETCH_SIGNED | (uint32_t)!info->normalized * FETCH_INTEGER |
			(uint32_t)info->format << FETCH_FORMAT_SHIFT;
		fetch[2] = (source[2] & ~(FETCH_OFFSET_MASK | FETCH_STRIDE_MASK)) |
			element->offset_bytes / 4 << FETCH_OFFSET_SHIFT | stride_bytes / 4;
	}
	__asm__ volatile("sync" ::: "memory");
	// The GPU may hold the shader as it was.
	xsdk_gpu_microcode_changed();
	return STATUS_SUCCESS;
}

static bool is_exec(uint32_t opcode)
{
	return (opcode >= CF_EXEC_FIRST && opcode <= CF_EXEC_LAST) || opcode == CF_EXEC_PRED_CLEAN ||
		opcode == CF_EXEC_PRED_CLEAN_END;
}

// Each texture fetch of one exec, from the source, its constant moved if write; false if one goes past the slots or the
// code.
static bool move_exec_textures(XsdkShader *shader, uint32_t exec, uint32_t first_slot, bool write)
{
	const uint32_t address = exec & EXEC_ADDRESS_MASK;
	const uint32_t count = exec >> EXEC_COUNT_SHIFT & EXEC_COUNT_MASK;
	const uint32_t sequence = exec >> EXEC_SEQUENCE_SHIFT;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t slot = address + i;
		if (!(sequence >> (2 * i) & 1))
			continue;
		if ((slot + 1) * SLOT_DWORDS > shader->dword_count)
			return false;
		const uint32_t word = shader->source[slot * SLOT_DWORDS];
		const uint32_t opcode = word & FETCH_OPCODE_MASK;
		if (opcode == FETCH_OPCODE_VERTEX || opcode >= FETCH_OPCODE_SET_LOD)
			continue;
		const uint32_t constant = (word & TEXTURE_CONSTANT_MASK) >> FETCH_CONSTANT_INDEX_SHIFT;
		if (constant + first_slot >= TEXTURE_SLOTS)
			return false;
		if (write)
			shader->microcode[slot * SLOT_DWORDS] =
				(word & ~TEXTURE_CONSTANT_MASK) | (constant + first_slot) << FETCH_CONSTANT_INDEX_SHIFT;
	}
	return true;
}

// The control flow ends where the first exec's instructions begin, as Xenia finds it
// (xenia:src/xenia/gpu/shader_translator.cc:60-72).
static bool move_textures(XsdkShader *shader, uint32_t first_slot, bool write)
{
	uint32_t pairs = shader->dword_count / SLOT_DWORDS;
	for (uint32_t pair = 0; pair < pairs; pair++) {
		const uint32_t *const d = &shader->source[pair * SLOT_DWORDS];
		const uint32_t words[2][2] = { { d[0], d[1] & 0xFFFF }, { d[1] >> 16 | d[2] << 16, d[2] >> 16 } };
		for (int i = 0; i < 2; i++) {
			if (!is_exec(words[i][1] >> CF_OPCODE_SHIFT & CF_OPCODE_MASK))
				continue;
			const uint32_t address = words[i][0] & EXEC_ADDRESS_MASK;
			pairs = address < pairs ? address : pairs;
			if (!move_exec_textures(shader, words[i][0], first_slot, write))
				return false;
		}
	}
	return true;
}

NTSTATUS xsdk_shader_move_textures(XsdkShader *shader, uint32_t first_slot)
{
	// Checked whole first, as a layout is.
	if (!move_textures(shader, first_slot, false))
		return reject("texture fetch past the fetch constants or the microcode");
	(void)move_textures(shader, first_slot, true);
	__asm__ volatile("sync" ::: "memory");
	xsdk_gpu_microcode_changed();
	return STATUS_SUCCESS;
}

// Each export from the source, linked; the microcode is written only where it changes, so a pair linked already costs
// no reload.
NTSTATUS xsdk_shader_link(XsdkShader *vertex, const XsdkShader *pixel)
{
	assert(vertex->type == XSDK_SHADER_VERTEX && pixel->type == XSDK_SHADER_PIXEL);
	uint8_t links[XSDK_XSC_INTERPOLATORS];
	const int32_t exported = xsdk_xsc_link(
		vertex->interpolators, vertex->interpolator_count, pixel->interpolators, pixel->interpolator_count, links);
	if (exported == XSDK_XSC_BY_LOCATION)
		return STATUS_SUCCESS;
	if (exported == XSDK_XSC_UNLINKABLE)
		return reject("one shader's interpolators link by semantic and the other's by location");
	for (uint32_t i = 0; i < vertex->export_slot_count; i++) {
		if (((vertex->export_slots[i] & EXPORT_SLOT_MASK) + 1) * SLOT_DWORDS > vertex->dword_count)
			return reject("export slot out of range");
	}
	const uint32_t control = (vertex->program_control & ~(uint32_t)EXPORT_COUNT_MASK) |
		(uint32_t)(exported ? exported - 1 : 0) << EXPORT_COUNT_SHIFT;
	bool changed = control != vertex->program_control;
	vertex->program_control = control;
	for (uint32_t i = 0; i < vertex->export_slot_count; i++) {
		const uint32_t at = (vertex->export_slots[i] & EXPORT_SLOT_MASK) * SLOT_DWORDS;
		const uint32_t word = xsdk_xsc_link_export(vertex->source[at], links);
		if (vertex->microcode[at] != word) {
			vertex->microcode[at] = word;
			changed = true;
		}
	}
	if (!changed)
		return STATUS_SUCCESS;
	__asm__ volatile("sync" ::: "memory");
	// The GPU may hold the shader as it was, and its export count goes with the program registers.
	xsdk_gpu_microcode_changed();
	return STATUS_SUCCESS;
}

void xsdk_shader_free(XsdkShader *shader)
{
	// Another shader may come to sit where this one was.
	xsdk_gpu_microcode_changed();
	xsdk_microcode_free(shader->microcode, shader->dword_count * 4);
	*shader = (XsdkShader){ .microcode = NULL };
}
