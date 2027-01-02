#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xsc_private.h"

// Types and the shader interface, as xenos-toolchain/xsc/resolve.py resolves them.

enum {
	SC_UNIFORM_CONSTANT = 0,
	SC_INPUT = 1,
	SC_UNIFORM = 2,
	SC_OUTPUT = 3,
	SC_PUSH_CONSTANT = 9,
	BUILTIN_POSITION = 0,
	BUILTIN_POINT_SIZE = 1,
	BUILTIN_CLIP_DISTANCE = 3,
	BUILTIN_CULL_DISTANCE = 4,
	BUILTIN_VERTEX_ID = 5,
	BUILTIN_INSTANCE_ID = 6,
	BUILTIN_FRAG_COORD = 15,
	BUILTIN_POINT_COORD = 16,
	BUILTIN_FRONT_FACING = 17,
	BUILTIN_SAMPLE_MASK = 20,
	BUILTIN_FRAG_DEPTH = 22,
	// Vulkan's gl_VertexIndex, firstVertex or vertexOffset included, and gl_InstanceIndex, firstInstance included.
	BUILTIN_VERTEX_INDEX = 42,
	BUILTIN_INSTANCE_INDEX = 43,
	// The console loads float constants from memory in whole groups of 4 (docs/HARDWARE.md, "Constants loaded from
	// memory go in groups of 4 too").
	CONSTANT_GROUP = 4,
	DEFAULT_STRIDE = 16,
	NAME_BYTES = 32,
	// A texture fetch names one of 32 fetch constants (xenia:src/xenia/gpu/ucode.h:849).
	TEXTURE_SLOTS = 32,
};

static const char *const type_names[] = { "none", "void", "bool", "int", "float", "vector", "matrix", "image",
	"sampler", "sampledimage", "array", "struct", "pointer", "function" };

const char *xsdk_xsc_type_kind_name(XscTypeKind kind)
{
	return type_names[kind];
}

XscType *xsdk_xsc_resolve_types(Xsc *x, const XscModule *m)
{
	XscType *const types = xsdk_xsc_alloc(x, (size_t)m->id_limit * sizeof *types);
	if (!types)
		return NULL;
	for (uint32_t id = 0; id < m->id_limit; id++)
		types[id].dim = XSC_NONE;
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		uint32_t count;
		const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
		XscType t = { .dim = XSC_NONE };
		switch (ins->opcode) {
		case SPV_TYPE_VOID:
			t.kind = XSC_TYPE_VOID;
			break;
		case SPV_TYPE_BOOL:
			t.kind = XSC_TYPE_BOOL;
			break;
		case SPV_TYPE_INT:
			t.kind = XSC_TYPE_INT;
			break;
		case SPV_TYPE_FLOAT:
			t.kind = XSC_TYPE_FLOAT;
			break;
		case SPV_TYPE_VECTOR:
		case SPV_TYPE_MATRIX:
		case SPV_TYPE_ARRAY:
			t.kind = ins->opcode == SPV_TYPE_VECTOR ? XSC_TYPE_VECTOR
				: ins->opcode == SPV_TYPE_MATRIX    ? XSC_TYPE_MATRIX
													: XSC_TYPE_ARRAY;
			t.comp = xsdk_xsc_operand(ins, 0);
			t.count = xsdk_xsc_operand(ins, 1);
			break;
		case SPV_TYPE_IMAGE:
			t.kind = XSC_TYPE_IMAGE;
			t.comp = xsdk_xsc_operand(ins, 0);
			t.dim = xsdk_xsc_operand(ins, 1);
			t.depth = xsdk_xsc_operand(ins, 2) == 1;
			break;
		case SPV_TYPE_SAMPLER:
			t.kind = XSC_TYPE_SAMPLER;
			break;
		case SPV_TYPE_SAMPLED_IMAGE:
			t.kind = XSC_TYPE_SAMPLED_IMAGE;
			t.comp = xsdk_xsc_operand(ins, 0);
			break;
		case SPV_TYPE_STRUCT:
			t.kind = XSC_TYPE_STRUCT;
			t.members = ops;
			t.member_count = count;
			break;
		case SPV_TYPE_POINTER:
			t.kind = XSC_TYPE_POINTER;
			t.storage_class = xsdk_xsc_operand(ins, 0);
			t.comp = xsdk_xsc_operand(ins, 1);
			break;
		case SPV_TYPE_FUNCTION:
			t.kind = XSC_TYPE_FUNCTION;
			break;
		default:
			continue;
		}
		if (ins->result_id < m->id_limit)
			types[ins->result_id] = t;
	}
	return types;
}

const XscType *xsdk_xsc_type(const XscModule *m, const XscType *types, uint64_t id)
{
	if (id >= m->id_limit || types[id].kind == XSC_TYPE_NONE)
		return NULL;
	return &types[id];
}

// A member's decoration of a kind, its first argument or fallback; -1 for a decoration with none.
static int64_t member_arg(const XscModule *m, uint32_t target, uint32_t member, uint32_t decoration, int64_t fallback)
{
	return xsdk_xsc_decoration_arg(xsdk_xsc_member_decoration(m, target, member, decoration), fallback);
}

// Bytes a block member of this type spans, by its std140 decorations; -1, with the error set, for one it can't size.
static int64_t type_bytes(
	Xsc *x, const XscModule *m, const XscType *types, uint64_t tid, int64_t member_struct, int64_t member_index)
{
	const XscType *const t = xsdk_xsc_type(m, types, tid);
	if (!t || t->kind == XSC_TYPE_FLOAT || t->kind == XSC_TYPE_INT || t->kind == XSC_TYPE_BOOL)
		return 4;
	if (t->kind == XSC_TYPE_VECTOR)
		return 4 * (int64_t)t->count;
	if (t->kind == XSC_TYPE_MATRIX) {
		const bool member = member_struct != XSC_NONE;
		const int64_t stride = member
			? member_arg(m, (uint32_t)member_struct, (uint32_t)member_index, SPV_DEC_MATRIX_STRIDE, DEFAULT_STRIDE)
			: DEFAULT_STRIDE;
		const XscType *const col = xsdk_xsc_type(m, types, t->comp);
		const int64_t rows = col && col->kind == XSC_TYPE_VECTOR ? col->count : 1;
		const bool row_major =
			member && xsdk_xsc_member_decoration(m, (uint32_t)member_struct, (uint32_t)member_index, SPV_DEC_ROW_MAJOR);
		return stride * (row_major ? rows : t->count);
	}
	if (t->kind == XSC_TYPE_ARRAY) {
		const int64_t stride =
			xsdk_xsc_decoration_arg(xsdk_xsc_decoration(m, (uint32_t)tid, SPV_DEC_ARRAY_STRIDE), DEFAULT_STRIDE);
		const XscInstr *const lc = xsdk_xsc_by_result(m, t->count);
		const int64_t length = lc && lc->opcode == SPV_CONSTANT ? xsdk_xsc_operand(lc, 0) : 1;
		return stride * length;
	}
	if (t->kind == XSC_TYPE_STRUCT) {
		int64_t most = 0;
		for (uint32_t i = 0; i < t->member_count; i++) {
			const int64_t offset = member_arg(m, (uint32_t)tid, i, SPV_DEC_OFFSET, 0);
			const int64_t bytes = type_bytes(x, m, types, t->members[i], (int64_t)tid, i);
			if (bytes < 0)
				return -1;
			if (i == 0 || offset + bytes > most)
				most = offset + bytes;
		}
		return most;
	}
	xsdk_xsc_fail(x, XSDK_XSC_MALFORMED, "block member of type %s", xsdk_xsc_type_kind_name(t->kind));
	return -1;
}

static bool set_role(Xsc *x, XscInterface *si, uint32_t id, XscRole role)
{
	if (id >= si->role_limit)
		return xsdk_xsc_fail(x, XSDK_XSC_MALFORMED, "variable %%%u past the module's ids", (unsigned)id);
	si->roles[id] = role;
	return true;
}

static bool add_use(Xsc *x, XscVarUse **list, size_t *count, size_t *capacity, XscVarUse use)
{
	if (!xsdk_xsc_room(x, list, *count, capacity, sizeof **list))
		return false;
	(*list)[(*count)++] = use;
	return true;
}

static bool add_constant(Xsc *x, XscInterface *si, size_t *capacity, XscConstantSlot slot)
{
	if (!xsdk_xsc_room(x, &si->constants, si->constant_count, capacity, sizeof *si->constants))
		return false;
	si->constants[si->constant_count++] = slot;
	return true;
}

static bool add_sampler_dim(Xsc *x, XscInterface *si, size_t *capacity, int64_t slot, int64_t dim)
{
	if (!xsdk_xsc_room(x, &si->sampler_dims, si->sampler_dim_count, capacity, 2 * sizeof *si->sampler_dims))
		return false;
	// Two entries per pair: grown in pairs, counted in pairs.
	si->sampler_dims[2 * si->sampler_dim_count] = slot;
	si->sampler_dims[2 * si->sampler_dim_count + 1] = dim;
	si->sampler_dim_count++;
	return true;
}

bool xsdk_xsc_sampler_dim(const XscInterface *si, uint32_t slot, int64_t *dim)
{
	bool found = false;
	for (size_t i = 0; i < si->sampler_dim_count; i++) {
		if (si->sampler_dims[2 * i] == slot) {
			*dim = si->sampler_dims[2 * i + 1];
			found = true;
		}
	}
	return found;
}

const XscRole *xsdk_xsc_role(const XscInterface *si, uint32_t id)
{
	static const XscRole none = { XSC_ROLE_NONE, 0, 0, 0 };
	return id < si->role_limit ? &si->roles[id] : &none;
}

static uint32_t usage_for_vector(const XscModule *m, const XscType *types, int64_t pointee)
{
	const XscType *const shape = pointee == XSC_NONE ? NULL : xsdk_xsc_type(m, types, (uint64_t)pointee);
	return shape && shape->kind == XSC_TYPE_VECTOR && shape->count == 2 ? XSC_USAGE_TEXCOORD : XSC_USAGE_COLOR;
}

static uint32_t location_or_zero(const XscVar *v)
{
	return v->location == XSC_NONE ? 0 : (uint32_t)v->location;
}

enum {
	SEMANTIC_BYTES = 32,
	// A usage's index takes 4 bits of a vertex element (xsc_container.c; src/shader.c, PATCH_FIELD_MASK).
	MAX_USAGE_INDEX = 15,
	// The location of a GLSL vertex input that's TEXCOORD0 (vertex_usage).
	FIRST_TEXCOORD = 2,
};

// An HLSL semantic as glslang writes it, in capitals, and the digits that end it: COLOR is COLOR0.
typedef struct {
	char name[SEMANTIC_BYTES];
	uint32_t index;
} Semantic;

// D3D9's declaration usages, numbered as libxenon has them (libxenon:drivers/xenos/xe.h:159-172).
static const char *const usages[] = { "POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD",
	"TANGENT", "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH", "SAMPLE" };

// A string decoration's text, cut to fit; its length.
static size_t decoration_text(const XscDecoration *d, char *text, size_t bytes)
{
	size_t length = 0;
	for (; length < bytes - 1 && length < 4 * (size_t)d->arg_count; length++) {
		text[length] = (char)(d->args[length / 4] >> 8 * (length % 4) & 0xFF);
		if (!text[length])
			break;
	}
	text[length] = '\0';
	return length;
}

// The variable's semantic; false for one without, as GLSL's are.
static bool semantic_of(const XscModule *m, uint32_t id, Semantic *s)
{
	const XscDecoration *const d = xsdk_xsc_decoration(m, id, SPV_DEC_USER_SEMANTIC);
	if (!d)
		return false;
	const size_t length = decoration_text(d, s->name, sizeof s->name);
	size_t digits = length;
	while (digits > 0 && s->name[digits - 1] >= '0' && s->name[digits - 1] <= '9')
		digits--;
	s->index = 0;
	for (size_t i = digits; i < length && s->index <= MAX_USAGE_INDEX; i++)
		s->index = s->index * 10 + (uint32_t)(s->name[i] - '0');
	s->name[digits] = '\0';
	return true;
}

static bool is_semantic(const Semantic *s, const char *name)
{
	return !strcmp(s->name, name) && s->index == 0;
}

static int64_t usage_of(const Semantic *s)
{
	for (size_t i = 0; i < sizeof usages / sizeof usages[0]; i++) {
		if (!strcmp(s->name, usages[i]))
			return s->index <= MAX_USAGE_INDEX ? (int64_t)i : XSC_NONE;
	}
	return XSC_NONE;
}

// An interpolator's semantic, its usage and index as its record holds them (xsc_private.h, XSC_SEMANTIC); refused where
// it isn't one of D3D9's usages.
static bool interpolator_semantic(Xsc *x, const XscVar *v, const Semantic *s, uint32_t *semantic)
{
	const int64_t usage = usage_of(s);
	if (usage == XSC_NONE)
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED,
			"interpolator %s's semantic %s%u: not one of D3D9's declaration usages at an index to %u", v->name, s->name,
			(unsigned)s->index, (unsigned)MAX_USAGE_INDEX);
	*semantic = XSC_SEMANTIC | (uint32_t)usage << XSC_SEMANTIC_USAGE_SHIFT | s->index;
	return true;
}

// A stage's interpolators with semantics, sorted by them, take interpolators from 0 in that order, so it declares only
// those it reads or writes; xsdk links the two stages by semantic when a title pairs them (src/shader.c,
// xsdk_shader_link). One with a semantic beside one without, or two of one semantic, is refused.
static bool pack_semantics(Xsc *x, XscInterface *si, XscVarUse *uses, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		const bool semantic = uses[i].b & XSC_SEMANTIC;
		if (semantic != ((uses[0].b & XSC_SEMANTIC) != 0))
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s and %s: an interpolator without a semantic beside one with",
				uses[0].var->name, uses[i].var->name);
		if (!semantic)
			continue;
		if (i && uses[i].b == uses[i - 1].b)
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s and %s share semantic %s%u", uses[i - 1].var->name,
				uses[i].var->name, usages[uses[i].b >> XSC_SEMANTIC_USAGE_SHIFT & XSC_SEMANTIC_FIELD_MASK],
				(unsigned)(uses[i].b & XSC_SEMANTIC_FIELD_MASK));
		if (i >= XSDK_XSC_INTERPOLATORS)
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s: more than %u interpolators", uses[i].var->name,
				(unsigned)XSDK_XSC_INTERPOLATORS);
		uses[i].a = (uint32_t)i;
		si->roles[uses[i].var->vid].a = (int64_t)i;
	}
	return true;
}

// A varying's interpolators, a semantic's one, or a matrix's one a column at the semantic's index and those after it,
// as a location a column (Vulkan 1.0, "Location Assignment") and glslang gives HLSL's row c column c: so TEXCOORD2's
// float3x3 is TEXCOORD2 to 4.
static bool add_varying(Xsc *x, const XscModule *m, const XscType *types, XscVarUse **list, size_t *count,
	size_t *capacity, const XscVar *v, uint32_t r, uint32_t semantic)
{
	const XscType *const t = v->pointee == XSC_NONE ? NULL : xsdk_xsc_type(m, types, (uint64_t)v->pointee);
	const uint32_t columns = t && t->kind == XSC_TYPE_MATRIX && (semantic & XSC_SEMANTIC) ? t->count : 1;
	if (columns > 1 && (semantic & XSC_SEMANTIC_FIELD_MASK) + columns - 1 > MAX_USAGE_INDEX)
		return xsdk_xsc_fail(
			x, XSDK_XSC_REFUSED, "matrix %s's columns past semantic index %u", v->name, (unsigned)MAX_USAGE_INDEX);
	for (uint32_t c = 0; c < columns; c++) {
		if (!add_use(x, list, count, capacity, (XscVarUse){ v, r + c, semantic + c }))
			return false;
	}
	return true;
}

typedef struct {
	size_t vfetch;
	size_t interp_out;
	size_t interp_in;
	size_t color_out;
	size_t samplers;
	size_t constants;
	size_t blocks;
	size_t sampler_dims;
	size_t pending;
	size_t vulkan_samplers;
	size_t comparisons;
} ListCapacities;

typedef struct {
	bool push;
	const XscVar *var;
} PendingBlock;

static int64_t round_up(int64_t reg, int64_t group)
{
	return (reg + group - 1) / group * group;
}

static bool block_before(const PendingBlock *a, const PendingBlock *b)
{
	const int64_t a_key[3] = { !a->push, a->var->descriptor_set == XSC_NONE ? 0 : a->var->descriptor_set,
		a->var->binding == XSC_NONE ? 0 : a->var->binding };
	const int64_t b_key[3] = { !b->push, b->var->descriptor_set == XSC_NONE ? 0 : b->var->descriptor_set,
		b->var->binding == XSC_NONE ? 0 : b->var->binding };
	for (int i = 0; i < 3; i++) {
		if (a_key[i] != b_key[i])
			return a_key[i] < b_key[i];
	}
	return false;
}

// Registers for each block, push constants first, then (set, binding); each uniform block has whole groups of 4 to
// itself (resolve.py _assign_blocks).
static bool assign_blocks(Xsc *x, const XscModule *m, const XscType *types, XscInterface *si, PendingBlock *pending,
	size_t pending_count, int64_t first_reg, ListCapacities *capacity, int64_t *end)
{
	// Python's sort is stable: an insertion sort keeps equal keys in their order.
	for (size_t i = 1; i < pending_count; i++) {
		const PendingBlock moving = pending[i];
		size_t j = i;
		for (; j > 0 && block_before(&moving, &pending[j - 1]); j--)
			pending[j] = pending[j - 1];
		pending[j] = moving;
	}
	int64_t reg = first_reg;
	for (size_t b = 0; b < pending_count; b++) {
		const XscVar *const v = pending[b].var;
		if (!pending[b].push)
			reg = round_up(reg, CONSTANT_GROUP);
		const int64_t bytes = type_bytes(x, m, types, (uint64_t)v->pointee, XSC_NONE, 0);
		if (bytes < 0)
			return false;
		const int64_t regs = (bytes + 15) / 16;
		if (!set_role(x, si, v->vid, (XscRole){ XSC_ROLE_BLOCK, (int64_t)si->block_count, 0, 0 }))
			return false;
		if (!xsdk_xsc_room(x, &si->blocks, si->block_count, &capacity->blocks, sizeof *si->blocks))
			return false;
		si->blocks[si->block_count++] = (XscBlock){ .push = pending[b].push,
			.var = v,
			.struct_type = (uint32_t)v->pointee,
			.reg = (uint32_t)reg,
			.regs = (uint32_t)regs };
		const XscType *const st = xsdk_xsc_type(m, types, (uint64_t)v->pointee);
		for (uint32_t mi = 0; st && mi < st->member_count; mi++) {
			const int64_t off = member_arg(m, (uint32_t)v->pointee, mi, SPV_DEC_OFFSET, 16 * (int64_t)mi);
			const int64_t member_bytes = type_bytes(x, m, types, st->members[mi], v->pointee, mi);
			if (member_bytes < 0)
				return false;
			const int64_t mregs = (member_bytes + off % 16 + 15) / 16;
			const char *name = xsdk_xsc_member_name(m, (uint32_t)v->pointee, mi);
			if (!name) {
				char text[NAME_BYTES];
				const int length = snprintf(text, sizeof text, "m%u", (unsigned)mi);
				name = xsdk_xsc_copy_text(x, text, (size_t)length);
				if (!name)
					return false;
			}
			const XscConstantSlot slot = { name, (uint32_t)(reg + off / 16), (uint32_t)mregs, (int32_t)mi,
				(int32_t)si->block_count - 1, false, 0, 0 };
			if (!add_constant(x, si, &capacity->constants, slot))
				return false;
		}
		reg += regs;
		if (!pending[b].push)
			reg = round_up(reg, CONSTANT_GROUP);
	}
	*end = reg;
	return true;
}

static bool read_vars(Xsc *x, const XscModule *m, const XscType *types, XscVar **vars, size_t *var_count)
{
	size_t capacity = 0;
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		if (ins->opcode != SPV_VARIABLE)
			continue;
		const XscType *const ptr = xsdk_xsc_type(m, types, ins->result_type);
		const uint32_t id = ins->result_id;
		if (!xsdk_xsc_room(x, vars, *var_count, &capacity, sizeof **vars))
			return false;
		(*vars)[(*var_count)++] = (XscVar){ .vid = id,
			.name = xsdk_xsc_name(m, id, ""),
			.storage_class = xsdk_xsc_operand(ins, 0),
			.pointee = ptr ? (int64_t)ptr->comp : XSC_NONE,
			.location = xsdk_xsc_decoration_arg(xsdk_xsc_decoration(m, id, SPV_DEC_LOCATION), XSC_NONE),
			.binding = xsdk_xsc_decoration_arg(xsdk_xsc_decoration(m, id, SPV_DEC_BINDING), XSC_NONE),
			.builtin = xsdk_xsc_decoration_arg(xsdk_xsc_decoration(m, id, SPV_DEC_BUILTIN), XSC_NONE),
			.descriptor_set = xsdk_xsc_decoration_arg(xsdk_xsc_decoration(m, id, SPV_DEC_DESCRIPTOR_SET), XSC_NONE) };
	}
	return true;
}

// A vertex input's usage and index: its semantic's, or from its location, 0 POSITION, 1 COLOR, then TEXCOORD.
static bool vertex_usage(Xsc *x, const XscModule *m, const XscVar *v, XscVarUse *use)
{
	Semantic s;
	if (!semantic_of(m, v->vid, &s)) {
		const uint32_t loc = location_or_zero(v);
		const uint32_t usage = loc == 0 ? XSC_USAGE_POSITION : loc == 1 ? XSC_USAGE_COLOR : XSC_USAGE_TEXCOORD;
		*use = (XscVarUse){ v, usage, loc > FIRST_TEXCOORD ? loc - FIRST_TEXCOORD : 0 };
		return true;
	}
	const int64_t usage = usage_of(&s);
	if (usage == XSC_NONE)
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED,
			"vertex input %s's semantic %s%u: not one of D3D9's declaration usages at an index to %u", v->name, s.name,
			(unsigned)s.index, (unsigned)MAX_USAGE_INDEX);
	*use = (XscVarUse){ v, (uint32_t)usage, s.index };
	return true;
}

// Whether a variable is an array's element past its first, which glslang makes of HLSL's array in a struct, giving each
// element the array's semantic: its name, s.t[1] or s.a[1].y, says which it is.
static bool later_element(const XscVar *v)
{
	for (const char *index = strchr(v->name, '['); index; index = strchr(index + 1, '[')) {
		if (index[1] != '0')
			return true;
	}
	return false;
}

// A stage's variables, for what one's location says beside the others'.
typedef struct {
	const XscVar *vars;
	size_t count;
} VarList;

// Whether a variable without a name may be such an element. glslang numbers an array's elements' locations in turn and
// drops the ones not read, so it isn't one if another semantic holds each location below its own.
static bool may_be_later(const XscModule *m, const XscType *types, const VarList *list, const XscVar *v)
{
	Semantic own, s;
	if (v->name[0] || !semantic_of(m, v->vid, &own))
		return false;
	uint32_t held = 0;
	for (size_t i = 0; i < list->count; i++) {
		const XscVar *const other = &list->vars[i];
		const XscType *const t = other->pointee == XSC_NONE ? NULL : xsdk_xsc_type(m, types, (uint64_t)other->pointee);
		if (other->storage_class != v->storage_class || other->location == XSC_NONE ||
			!semantic_of(m, other->vid, &s) || (is_semantic(&s, own.name) && s.index == own.index))
			continue;
		const int64_t end = other->location + (t && t->kind == XSC_TYPE_MATRIX ? (int64_t)t->count : 1);
		for (int64_t at = other->location; at < end && at < XSDK_XSC_INTERPOLATORS + FIRST_TEXCOORD; at++)
			held |= 1u << at;
	}
	const int64_t below = v->location;
	return below == XSC_NONE || below > XSDK_XSC_INTERPOLATORS + FIRST_TEXCOORD || (~held & ((1u << below) - 1));
}

// Refuses an input or output xost would read or write other than where it says: from a component of its location but
// the first, at a location past the stage's, or an array, whose elements past its first have none, as a vertex input's
// matrix hasn't for its columns. GLSL's are apart by now (xsdk_xsc_split_varyings); these have an HLSL semantic.
static bool check_location(
	Xsc *x, const XscModule *m, const XscType *types, const XscInterface *si, const VarList *list, const XscVar *v)
{
	const bool vertex_input = !si->pixel && v->storage_class == SC_INPUT;
	const bool color = si->pixel && v->storage_class == SC_OUTPUT;
	const XscType *const t = v->pointee == XSC_NONE ? NULL : xsdk_xsc_type(m, types, (uint64_t)v->pointee);
	const uint32_t locations = vertex_input ? MAX_USAGE_INDEX + 1 + FIRST_TEXCOORD : XSDK_XSC_INTERPOLATORS;
	if (v->builtin != XSC_NONE)
		return true;
	if (xsdk_xsc_decoration_arg(xsdk_xsc_decoration(m, v->vid, SPV_DEC_COMPONENT), 0))
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s at a component of its location but the first (v1)", v->name);
	const bool semantic = xsdk_xsc_decoration(m, v->vid, SPV_DEC_USER_SEMANTIC) != NULL;
	const bool whole =
		t && (t->kind == XSC_TYPE_ARRAY || t->kind == XSC_TYPE_STRUCT || (t->kind == XSC_TYPE_MATRIX && vertex_input));
	if (whole || (semantic && later_element(v)))
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s: an array or matrix with an HLSL semantic (v1)", v->name);
	if (!color && may_be_later(m, types, list, v))
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED,
			"the variable at location %u has a semantic and no name, which would say whether it's an array's element "
			"past the first; keep the SPIR-V's names (v1)",
			(unsigned)location_or_zero(v));
	if (!color && !semantic && location_or_zero(v) >= locations)
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s at location %u, past the stage's %u", v->name,
			(unsigned)location_or_zero(v), (unsigned)locations);
	return true;
}

static bool resolve_input(Xsc *x, const XscModule *m, const XscType *types, XscInterface *si, const VarList *list,
	const XscVar *v, ListCapacities *capacity)
{
	if (v->builtin == BUILTIN_VERTEX_ID || v->builtin == BUILTIN_INSTANCE_ID)
		return true;
	if (!check_location(x, m, types, si, list, v))
		return false;
	if (!si->pixel) {
		XscVarUse use = { .var = v };
		if (!vertex_usage(x, m, v, &use) || !add_use(x, &si->vfetch, &si->vfetch_count, &capacity->vfetch, use))
			return false;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_VFETCH, (int64_t)si->vfetch_count - 1, 0, 0 });
	}
	Semantic s;
	const bool hlsl = v->builtin == XSC_NONE && semantic_of(m, v->vid, &s);
	if (v->builtin == BUILTIN_FRAG_COORD) {
		si->frag_coord = v;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_FRAG_COORD, 0, 0, 0 });
	}
	// D3D9's VPOS and VFACE come from the pixel parameters, as gl_FragCoord and gl_FrontFacing do
	// (xsc_lower_fragment.c).
	if (hlsl && is_semantic(&s, "VPOS")) {
		si->vpos = v;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_FRAG_COORD, 0, 0, 0 });
	}
	if (hlsl && is_semantic(&s, "VFACE")) {
		si->vface = v;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_FRONT_FACING, 0, 0, 0 });
	}
	if (v->builtin == BUILTIN_FRONT_FACING) {
		si->front_facing = v;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_FRONT_FACING, 0, 0, 0 });
	}
	// gl_PointCoord shares gl_FragCoord's pixel parameters (xsc_lower_fragment.c).
	if (v->builtin == BUILTIN_POINT_COORD) {
		si->point_coord = v;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_POINT_COORD, 0, 0, 0 });
	}
	// A semantic sorts by itself until pack_semantics numbers them.
	uint32_t semantic = usage_for_vector(m, types, v->pointee);
	if (hlsl && !interpolator_semantic(x, v, &s, &semantic))
		return false;
	const uint32_t r = hlsl ? semantic : location_or_zero(v);
	if (!add_varying(x, m, types, &si->interp_in, &si->interp_in_count, &capacity->interp_in, v, r, semantic))
		return false;
	return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_INTERP_IN, r, 0, 0 });
}

static bool resolve_output(Xsc *x, const XscModule *m, const XscType *types, XscInterface *si, const VarList *list,
	const XscVar *v, ListCapacities *capacity)
{
	const XscType *const st = v->pointee == XSC_NONE ? NULL : xsdk_xsc_type(m, types, (uint64_t)v->pointee);
	if (st && st->kind == XSC_TYPE_STRUCT && !xsdk_xsc_decoration(m, v->vid, SPV_DEC_USER_SEMANTIC)) {
		// gl_PerVertex: the member decorated BuiltIn Position is gl_Position.
		for (uint32_t mi = 0; mi < st->member_count; mi++) {
			for (size_t i = 0; i < m->member_decoration_count; i++) {
				const XscDecoration *const d = &m->member_decorations[i];
				if (d->target != (uint32_t)v->pointee || d->member != mi || d->decoration != SPV_DEC_BUILTIN ||
					!d->arg_count || d->args[0] != BUILTIN_POSITION)
					continue;
				si->position_out = v->vid;
				if (!set_role(x, si, v->vid, (XscRole){ XSC_ROLE_POSITION_STRUCT, mi, 0, 0 }))
					return false;
			}
		}
		return true;
	}
	if (v->builtin == BUILTIN_POSITION) {
		si->position_out = v->vid;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_POSITION_STRUCT, XSC_NONE, 0, 0 });
	}
	if (v->builtin == BUILTIN_FRAG_DEPTH && si->pixel)
		si->frag_depth = v;
	Semantic s;
	const bool hlsl = semantic_of(m, v->vid, &s);
	// A PSIZE out parameter, which glslang makes a PointSize of its own, outside gl_PerVertex.
	if (hlsl && !si->pixel && v->builtin == BUILTIN_POINT_SIZE)
		si->point_size = v;
	if (v->builtin != XSC_NONE)
		return true;
	if (!check_location(x, m, types, si, list, v))
		return false;
	// D3D9's POSITION, PSIZE and DEPTH, which glslang makes built-ins only as out parameters.
	if (hlsl && !si->pixel && is_semantic(&s, "POSITION")) {
		si->position_out = v->vid;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_POSITION_STRUCT, XSC_NONE, 0, 0 });
	}
	if (hlsl && !si->pixel && is_semantic(&s, "PSIZE")) {
		si->point_size = v;
		return true;
	}
	if (hlsl && si->pixel && is_semantic(&s, "DEPTH")) {
		si->frag_depth = v;
		return true;
	}
	uint32_t loc = location_or_zero(v);
	if (!si->pixel) {
		uint32_t semantic = usage_for_vector(m, types, v->pointee);
		if (hlsl && !interpolator_semantic(x, v, &s, &semantic))
			return false;
		loc = hlsl ? semantic : loc;
		if (!add_varying(x, m, types, &si->interp_out, &si->interp_out_count, &capacity->interp_out, v, loc, semantic))
			return false;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_INTERP_OUT, loc, 0, 0 });
	}
	// COLORn is target n; SV_Target's location is glslang's.
	if (hlsl && !strcmp(s.name, "COLOR"))
		loc = s.index;
	if (!add_use(x, &si->color_out, &si->color_out_count, &capacity->color_out, (XscVarUse){ v, loc, 0 }))
		return false;
	return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_COLOR, loc, 0, 0 });
}

static const XscType *image_of(const XscModule *m, const XscType *types, const XscType *st)
{
	const XscType *const img = st->kind == XSC_TYPE_SAMPLED_IMAGE ? xsdk_xsc_type(m, types, st->comp) : st;
	return img && img->kind == XSC_TYPE_IMAGE ? img : NULL;
}

static int64_t image_dim(const XscModule *m, const XscType *types, const XscType *st)
{
	const XscType *const img = image_of(m, types, st);
	return img ? img->dim : XSC_NONE;
}

static bool resolve_uniform_constant(Xsc *x, const XscModule *m, const XscType *types, XscInterface *si,
	const XscVar *v, int64_t *next_const, const XscVar ***vulkan_samplers, size_t *vulkan_count,
	ListCapacities *capacity)
{
	const XscType *const st = v->pointee == XSC_NONE ? NULL : xsdk_xsc_type(m, types, (uint64_t)v->pointee);
	if (!st)
		return true;
	const bool image = st->kind == XSC_TYPE_SAMPLED_IMAGE || st->kind == XSC_TYPE_IMAGE || st->kind == XSC_TYPE_SAMPLER;
	if (image && v->descriptor_set != XSC_NONE) {
		if (!xsdk_xsc_room(x, vulkan_samplers, *vulkan_count, &capacity->vulkan_samplers, sizeof **vulkan_samplers))
			return false;
		(*vulkan_samplers)[(*vulkan_count)++] = v;
		return true;
	}
	if (image) {
		const int64_t slot = v->binding != XSC_NONE ? v->binding : (int64_t)si->sampler_count;
		const int64_t dim = image_dim(m, types, st);
		if (!add_use(x, &si->samplers, &si->sampler_count, &capacity->samplers, (XscVarUse){ v, (uint32_t)slot, 0 }))
			return false;
		if (!add_sampler_dim(x, si, &capacity->sampler_dims, slot, dim))
			return false;
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_SAMPLER, slot, dim, XSC_NONE });
	}
	if (st->kind != XSC_TYPE_MATRIX && st->kind != XSC_TYPE_VECTOR && st->kind != XSC_TYPE_FLOAT &&
		st->kind != XSC_TYPE_ARRAY)
		return true;
	int64_t regs = st->kind == XSC_TYPE_MATRIX ? st->count : 1;
	int64_t elem_regs = 1;
	if (st->kind == XSC_TYPE_ARRAY) {
		// A uniform array: N contiguous registers, element i at base + i.
		const XscType *const elem = xsdk_xsc_type(m, types, st->comp);
		elem_regs = elem && elem->kind == XSC_TYPE_MATRIX ? elem->count : 1;
		const XscInstr *const lc = xsdk_xsc_by_result(m, st->count);
		const int64_t length = lc && lc->opcode == SPV_CONSTANT ? xsdk_xsc_operand(lc, 0) : 1;
		regs = (length > 1 ? length : 1) * elem_regs;
	}
	const int64_t reg = v->location != XSC_NONE ? v->location : *next_const;
	if (reg + regs > *next_const)
		*next_const = reg + regs;
	const char *name = v->name;
	if (!name[0]) {
		char text[NAME_BYTES];
		const int length = snprintf(text, sizeof text, "u%lld", (long long)reg);
		name = xsdk_xsc_copy_text(x, text, (size_t)length);
		if (!name)
			return false;
	}
	if (!add_constant(
			x, si, &capacity->constants, (XscConstantSlot){ name, (uint32_t)reg, (uint32_t)regs, -1, -1, false, 0, 0 }))
		return false;
	if (st->kind == XSC_TYPE_ARRAY)
		return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_ARRAY, reg, regs, elem_regs });
	return set_role(x, si, v->vid, (XscRole){ XSC_ROLE_CONSTANT, reg, regs, 0 });
}

static void sort_uses(XscVarUse *uses, size_t count, bool by_location)
{
	for (size_t i = 1; i < count; i++) {
		const XscVarUse moving = uses[i];
		const int64_t key = by_location ? location_or_zero(moving.var) : moving.a;
		size_t j = i;
		for (; j > 0; j--) {
			const int64_t before = by_location ? location_or_zero(uses[j - 1].var) : uses[j - 1].a;
			if (before <= key)
				break;
			uses[j] = uses[j - 1];
		}
		uses[j] = moving;
	}
}

static bool vulkan_sampler_before(const XscVar *a, const XscVar *b)
{
	if (a->descriptor_set != b->descriptor_set)
		return a->descriptor_set < b->descriptor_set;
	return (a->binding == XSC_NONE ? 0 : a->binding) < (b->binding == XSC_NONE ? 0 : b->binding);
}

static uint32_t binding_of(const XscVar *v)
{
	return v->binding == XSC_NONE ? 0 : (uint32_t)v->binding;
}

// HLSL's register(sN) is binding N and a sampler without one binding 0 (glslang:glslang/HLSL/hlslParseHelper.cpp:
// 6402-6412), so each takes its binding as its fetch constant, as D3D9's SetTexture(N) binds it; one whose binding a
// sampler before it took, as a sampler without a register beside one at s0 or another without, takes the lowest no
// binding names.
static bool hlsl_slots(Xsc *x, const XscVar **samplers, size_t count, int64_t *slots)
{
	uint32_t taken = 0;
	for (size_t i = 0; i < count; i++) {
		const uint32_t b = binding_of(samplers[i]);
		if (b >= TEXTURE_SLOTS)
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "sampler %s at s%u, past the %d fetch constants",
				samplers[i]->name, (unsigned)b, TEXTURE_SLOTS);
		slots[i] = taken >> b & 1 ? XSC_NONE : (int64_t)b;
		taken |= 1u << b;
	}
	for (size_t i = 0; i < count; i++) {
		uint32_t s = 0;
		while (slots[i] == XSC_NONE && s < TEXTURE_SLOTS && taken >> s & 1)
			s++;
		if (s == TEXTURE_SLOTS)
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "more samplers than the %d fetch constants", TEXTURE_SLOTS);
		if (slots[i] == XSC_NONE) {
			slots[i] = s;
			taken |= 1u << s;
		}
	}
	return true;
}

static bool add_vulkan_samplers(Xsc *x, const XscModule *m, const XscType *types, XscInterface *si,
	const XscVar **samplers, size_t count, ListCapacities *capacity)
{
	for (size_t i = 1; i < count; i++) {
		const XscVar *const moving = samplers[i];
		size_t j = i;
		for (; j > 0 && vulkan_sampler_before(moving, samplers[j - 1]); j--)
			samplers[j] = samplers[j - 1];
		samplers[j] = moving;
	}
	int64_t *const slots = xsdk_xsc_alloc(x, (count + 1) * sizeof *slots);
	if (!slots)
		return false;
	for (size_t i = 0; i < count; i++)
		slots[i] = (int64_t)i;
	if (xsdk_xsc_hlsl(m) && !hlsl_slots(x, samplers, count, slots))
		return false;
	for (size_t i = 0; i < count; i++) {
		const XscVar *const v = samplers[i];
		const XscType *const st = xsdk_xsc_type(m, types, (uint64_t)v->pointee);
		const int64_t dim = image_dim(m, types, st);
		if (!add_use(
				x, &si->samplers, &si->sampler_count, &capacity->samplers, (XscVarUse){ v, (uint32_t)slots[i], 0 }))
			return false;
		if (!add_sampler_dim(x, si, &capacity->sampler_dims, slots[i], dim))
			return false;
		if (!set_role(x, si, v->vid, (XscRole){ XSC_ROLE_SAMPLER, slots[i], dim, XSC_NONE }))
			return false;
	}
	return true;
}

// A register past the blocks for each sampler of a depth image, holding its compare op's weights, which the runtime
// writes from the sampler it binds: the comparison runs after the fetch.
static bool assign_comparisons(
	Xsc *x, const XscModule *m, const XscType *types, XscInterface *si, ListCapacities *capacity)
{
	for (size_t i = 0; i < si->sampler_count; i++) {
		const XscVarUse *const use = &si->samplers[i];
		const XscType *const st = xsdk_xsc_type(m, types, (uint64_t)use->var->pointee);
		const XscType *const img = st ? image_of(m, types, st) : NULL;
		if (!img || !img->depth)
			continue;
		const uint32_t reg = si->constant_end++;
		char text[NAME_BYTES];
		const int length = snprintf(text, sizeof text, "_compare%u", (unsigned)use->a);
		const char *const name = xsdk_xsc_copy_text(x, text, (size_t)length);
		if (!name ||
			!add_constant(x, si, &capacity->constants, (XscConstantSlot){ name, reg, 1, -1, -1, false, 0, 0 }) ||
			!add_use(x, &si->comparisons, &si->comparison_count, &capacity->comparisons,
				(XscVarUse){ use->var, reg, use->a }))
			return false;
		si->roles[use->var->vid].c = reg;
	}
	return true;
}

// Whether a block member is an int or a bool, which glslang makes an unsigned int, or a vector of them.
static bool integral(const XscModule *m, const XscType *types, const XscInterface *si, const XscConstantSlot *c)
{
	const XscType *const st = xsdk_xsc_type(m, types, si->blocks[c->block].struct_type);
	const XscType *t =
		st && (uint32_t)c->member < st->member_count ? xsdk_xsc_type(m, types, st->members[c->member]) : NULL;
	t = t && t->kind == XSC_TYPE_VECTOR ? xsdk_xsc_type(m, types, t->comp) : t;
	return t && (t->kind == XSC_TYPE_INT || t->kind == XSC_TYPE_BOOL);
}

// A block member's components' int signedness: 1 for HLSL's int, 0 for its bool, which glslang makes an unsigned int,
// and -1 for any other type.
static int64_t int_signedness(
	const XscModule *m, const XscType *types, const XscInterface *si, const XscConstantSlot *c)
{
	const XscType *const st = xsdk_xsc_type(m, types, si->blocks[c->block].struct_type);
	uint32_t tid = st && (uint32_t)c->member < st->member_count ? st->members[c->member] : 0;
	const XscType *t = xsdk_xsc_type(m, types, tid);
	while (t && (t->kind == XSC_TYPE_VECTOR || t->kind == XSC_TYPE_ARRAY)) {
		tid = t->comp;
		t = xsdk_xsc_type(m, types, tid);
	}
	const XscInstr *const it = t && t->kind == XSC_TYPE_INT ? xsdk_xsc_by_result(m, tid) : NULL;
	return it ? (int64_t)xsdk_xsc_operand(it, 1) : -1;
}

// A block member's register(bN) or register(iN), which glslang-xenon keeps as a UserSemantic beside any semantic
// (glslang-xenon:SPIRV/GlslangToSpv.cpp, decorateStructType); false for a member without one.
static bool member_register(const XscModule *m, uint32_t struct_type, uint32_t member, char *letter, uint32_t *index)
{
	static const char prefix[] = "register(";
	const size_t at = sizeof prefix - 1;
	for (size_t i = 0; i < m->member_decoration_count; i++) {
		const XscDecoration *const d = &m->member_decorations[i];
		if (d->target != struct_type || d->member != member || d->decoration != SPV_DEC_USER_SEMANTIC)
			continue;
		char text[SEMANTIC_BYTES];
		char *end;
		decoration_text(d, text, sizeof text);
		if (strncmp(text, prefix, at) || (text[at] != 'b' && text[at] != 'i') || text[at + 1] < '0' ||
			text[at + 1] > '9')
			continue;
		const unsigned long n = strtoul(text + at + 1, &end, 10);
		if (strcmp(end, ")"))
			continue;
		*letter = text[at];
		*index = (uint32_t)n;
		return true;
	}
	return false;
}

// D3D9 keeps bools in boolean registers, b#, and ints in integer ones, i#, apart from the floats; an HLSL member keeps
// its register for the constant xost reads it from (xsc_lower_flow.c). Another type in one, or two members in one
// register, are refused.
static bool d3d9_registers(Xsc *x, const XscModule *m, const XscType *types, XscInterface *si)
{
	for (size_t i = 0; i < si->constant_count; i++) {
		XscConstantSlot *const c = &si->constants[i];
		if (c->block < 0 ||
			!member_register(
				m, si->blocks[c->block].struct_type, (uint32_t)c->member, &c->d3d9_register, &c->d3d9_index))
			continue;
		if (int_signedness(m, types, si, c) != (c->d3d9_register == 'i'))
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s at register(%c%u): a b# register holds a bool, an i# an int",
				c->name, c->d3d9_register, (unsigned)c->d3d9_index);
		for (size_t j = 0; j < i; j++) {
			const XscConstantSlot *const o = &si->constants[j];
			if (o->d3d9_register == c->d3d9_register && o->d3d9_index == c->d3d9_index)
				return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s and %s share register(%c%u)", o->name, c->name,
					c->d3d9_register, (unsigned)c->d3d9_index);
		}
	}
	return true;
}

// An HLSL bool or int glslang packed into a register another member of its block holds, as i10's b0 and i0 over c0's
// array, takes a register of its own past the blocks, as glslang packs it beside the floats where D3D9 keeps b# and i#
// apart (glslang:glslang/HLSL/hlslParseHelper.cpp:6396-6431): the float D3D9 sets for it lands on no other constant.
// One alone in its register stays there, as a register(cN) puts it.
static bool move_shared(Xsc *x, const XscModule *m, const XscType *types, XscInterface *si)
{
	bool *const shared = xsdk_xsc_alloc(x, si->constant_count + 1);
	if (!shared)
		return false;
	for (size_t i = 0; i < si->constant_count; i++) {
		const XscConstantSlot *const c = &si->constants[i];
		for (size_t j = 0; c->block >= 0 && j < si->constant_count; j++) {
			const XscConstantSlot *const o = &si->constants[j];
			shared[i] =
				shared[i] || (j != i && o->block == c->block && o->reg < c->reg + c->regs && c->reg < o->reg + o->regs);
		}
	}
	for (size_t i = 0; i < si->constant_count; i++) {
		XscConstantSlot *const c = &si->constants[i];
		if (!shared[i] || !integral(m, types, si, c))
			continue;
		c->reg = si->constant_end++;
		c->regs = 1;
		c->moved = true;
	}
	return true;
}

// The instance group of a vertex shader reading gl_InstanceIndex, then the vertex base of one reading gl_VertexIndex,
// take the registers past the blocks, so they share no group of 4 with a uniform block the GPU may load, as a group
// loaded mustn't also be set (include/xsdk/gpu.h, xsdk_gpu_load_vertex_constants).
static bool assign_index(
	Xsc *x, XscInterface *si, const XscVar *vars, size_t var_count, int64_t builtin, XscRoleKind kind, int64_t *end)
{
	for (size_t i = 0; i < var_count && !si->pixel; i++) {
		if (vars[i].storage_class != SC_INPUT || vars[i].builtin != builtin)
			continue;
		if (!set_role(x, si, vars[i].vid, (XscRole){ kind, *end, 0, 0 }))
			return false;
		(*end)++;
	}
	return true;
}

int64_t xsdk_xsc_index_reg(const XscInterface *si, XscRoleKind kind)
{
	for (uint32_t id = 0; id < si->role_limit; id++) {
		if (si->roles[id].kind == kind)
			return si->roles[id].a;
	}
	return XSC_NONE;
}
bool xsdk_xsc_resolve_interface(Xsc *x, const XscModule *m, XscInterface *si)
{
	memset(si, 0, sizeof *si);
	if (!m->entry_point_count)
		return xsdk_xsc_fail(x, XSDK_XSC_MALFORMED, "list index out of range");
	const XscType *const types = xsdk_xsc_resolve_types(x, m);
	if (!types)
		return false;
	si->pixel = m->entry_points[0].model != 0;
	si->role_limit = m->id_limit;
	si->roles = xsdk_xsc_alloc(x, (size_t)m->id_limit * sizeof *si->roles);
	if (!si->roles)
		return false;
	XscVar *vars = NULL;
	size_t var_count = 0;
	if (!read_vars(x, m, types, &vars, &var_count))
		return false;
	const VarList list = { vars, var_count };
	ListCapacities capacity = { 0 };
	PendingBlock *pending = NULL;
	size_t pending_count = 0;
	const XscVar **vulkan_samplers = NULL;
	size_t vulkan_count = 0;
	int64_t next_const = 0;
	for (size_t i = 0; i < var_count; i++) {
		const XscVar *const v = &vars[i];
		bool ok = true;
		// A vertex shader's built-in isn't a stream: gl_InstanceIndex and gl_VertexIndex take a register past the
		// blocks each, and loading any other is refused.
		if (v->storage_class == SC_INPUT && (si->pixel || v->builtin == XSC_NONE)) {
			ok = resolve_input(x, m, types, si, &list, v, &capacity);
		} else if (v->storage_class == SC_OUTPUT) {
			ok = resolve_output(x, m, types, si, &list, v, &capacity);
		} else if (v->storage_class == SC_UNIFORM || v->storage_class == SC_PUSH_CONSTANT) {
			const XscType *const st = v->pointee == XSC_NONE ? NULL : xsdk_xsc_type(m, types, (uint64_t)v->pointee);
			if (st && st->kind == XSC_TYPE_STRUCT) {
				ok = xsdk_xsc_room(x, &pending, pending_count, &capacity.pending, sizeof *pending);
				if (ok)
					pending[pending_count++] = (PendingBlock){ v->storage_class == SC_PUSH_CONSTANT, v };
			}
		} else if (v->storage_class == SC_UNIFORM_CONSTANT) {
			ok = resolve_uniform_constant(x, m, types, si, v, &next_const, &vulkan_samplers, &vulkan_count, &capacity);
		}
		if (!ok)
			return false;
	}
	int64_t end;
	if (!assign_blocks(x, m, types, si, pending, pending_count, next_const, &capacity, &end) ||
		!assign_index(x, si, vars, var_count, BUILTIN_INSTANCE_INDEX, XSC_ROLE_INSTANCE_INDEX, &end) ||
		!assign_index(x, si, vars, var_count, BUILTIN_VERTEX_INDEX, XSC_ROLE_VERTEX_INDEX, &end))
		return false;
	si->constant_end = (uint32_t)end;
	if (xsdk_xsc_hlsl(m) && (!d3d9_registers(x, m, types, si) || !move_shared(x, m, types, si)))
		return false;
	if (!add_vulkan_samplers(x, m, types, si, vulkan_samplers, vulkan_count, &capacity) ||
		!assign_comparisons(x, m, types, si, &capacity))
		return false;
	sort_uses(si->vfetch, si->vfetch_count, true);
	sort_uses(si->interp_in, si->interp_in_count, false);
	sort_uses(si->interp_out, si->interp_out_count, false);
	return pack_semantics(x, si, si->interp_in, si->interp_in_count) &&
		pack_semantics(x, si, si->interp_out, si->interp_out_count);
}

// ---- built-ins ----

enum {
	MODEL_VERTEX = 0,
	MODEL_FRAGMENT = 4,
};

// GLSL's name for a BuiltIn (SPIR-V 1.0, section 3.21, and its extensions' own), or NULL.
static const char *builtin_name(uint32_t builtin, bool input)
{
	static const struct {
		uint32_t builtin;
		const char *name;
	} names[] = { { BUILTIN_POSITION, "gl_Position" }, { BUILTIN_POINT_SIZE, "gl_PointSize" },
		{ BUILTIN_CLIP_DISTANCE, "gl_ClipDistance" }, { BUILTIN_CULL_DISTANCE, "gl_CullDistance" },
		{ BUILTIN_VERTEX_ID, "gl_VertexID" }, { BUILTIN_INSTANCE_ID, "gl_InstanceID" }, { 7, "gl_PrimitiveID" },
		{ 9, "gl_Layer" }, { 10, "gl_ViewportIndex" }, { BUILTIN_FRAG_COORD, "gl_FragCoord" },
		{ BUILTIN_POINT_COORD, "gl_PointCoord" }, { BUILTIN_FRONT_FACING, "gl_FrontFacing" }, { 18, "gl_SampleID" },
		{ 19, "gl_SamplePosition" }, { BUILTIN_FRAG_DEPTH, "gl_FragDepth" }, { 23, "gl_HelperInvocation" },
		{ BUILTIN_VERTEX_INDEX, "gl_VertexIndex" }, { BUILTIN_INSTANCE_INDEX, "gl_InstanceIndex" },
		{ 4424, "gl_BaseVertexARB" }, { 4425, "gl_BaseInstanceARB" }, { 4426, "gl_DrawIDARB" },
		{ 4438, "gl_DeviceIndex" }, { 4440, "gl_ViewIndex" }, { 5014, "gl_FragStencilRefARB" },
		{ 5286, "gl_BaryCoordEXT" }, { 5287, "gl_BaryCoordNoPerspEXT" } };
	if (builtin == BUILTIN_SAMPLE_MASK)
		return input ? "gl_SampleMaskIn" : "gl_SampleMask";
	for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
		if (names[i].builtin == builtin)
			return names[i].name;
	}
	return NULL;
}

// The built-ins xost lowers. A vertex shader exports 16 interpolators, a position and a point's size with its edge and
// kill flags, a pixel shader four colours and a depth, and nothing else (xenia:src/xenia/gpu/ucode.h:1813-1842).
static bool knows_builtin(bool pixel, bool input, uint32_t builtin)
{
	if (pixel)
		return input
			? builtin == BUILTIN_FRAG_COORD || builtin == BUILTIN_POINT_COORD || builtin == BUILTIN_FRONT_FACING
			: builtin == BUILTIN_FRAG_DEPTH;
	// gl_CullDistance has an error of its own (xsc_lower_vertex.c).
	return input ? builtin == BUILTIN_VERTEX_INDEX || builtin == BUILTIN_INSTANCE_INDEX
				 : builtin == BUILTIN_POSITION || builtin == BUILTIN_POINT_SIZE || builtin == BUILTIN_CLIP_DISTANCE ||
			builtin == BUILTIN_CULL_DISTANCE;
}

static bool check_builtin(Xsc *x, bool pixel, bool input, const XscDecoration *d)
{
	const int64_t builtin = xsdk_xsc_decoration_arg(d, XSC_NONE);
	if (builtin == XSC_NONE || knows_builtin(pixel, input, (uint32_t)builtin))
		return true;
	const char *const name = builtin_name((uint32_t)builtin, input);
	char number[24];
	snprintf(number, sizeof number, "BuiltIn %u", (unsigned)builtin);
	return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s: a built-in xost doesn't %s in a %s shader (v1)",
		name ? name : number, input ? "read" : "write", pixel ? "pixel" : "vertex");
}

// One input or output a function's instruction takes: its own BuiltIn, or that of the member a chain picks from its
// block, or of each member where the block's taken whole.
static bool check_builtin_use(Xsc *x, const XscModule *m, bool pixel, const XscInstr *ins, uint32_t id)
{
	const XscInstr *const var = xsdk_xsc_by_result(m, id);
	const uint32_t storage = var && var->opcode == SPV_VARIABLE ? xsdk_xsc_operand(var, 0) : 0;
	if (!var || var->opcode != SPV_VARIABLE || (storage != SC_INPUT && storage != SC_OUTPUT))
		return true;
	const bool input = storage == SC_INPUT;
	if (!check_builtin(x, pixel, input, xsdk_xsc_decoration(m, id, SPV_DEC_BUILTIN)))
		return false;
	const XscInstr *const pointer = xsdk_xsc_by_result(m, var->result_type);
	const uint32_t type = pointer ? xsdk_xsc_operand(pointer, 1) : 0;
	const bool chain = ins->opcode == SPV_ACCESS_CHAIN || ins->opcode == SPV_IN_BOUNDS_ACCESS_CHAIN;
	const XscInstr *const index = chain ? xsdk_xsc_by_result(m, xsdk_xsc_operand(ins, 1)) : NULL;
	const bool known = index && index->opcode == SPV_CONSTANT;
	for (size_t i = 0; i < m->member_decoration_count; i++) {
		const XscDecoration *const d = &m->member_decorations[i];
		if (d->target == type && d->decoration == SPV_DEC_BUILTIN &&
			(!known || d->member == xsdk_xsc_operand(index, 0)) && !check_builtin(x, pixel, input, d))
			return false;
	}
	return true;
}

bool xsdk_xsc_check_builtins(Xsc *x, const XscModule *m)
{
	const uint32_t model = m->entry_point_count ? m->entry_points[0].model : MODEL_VERTEX;
	if (model != MODEL_VERTEX && model != MODEL_FRAGMENT)
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED,
			"an entry point of execution model %u, neither a vertex shader's nor a pixel shader's", (unsigned)model);
	bool in_function = false;
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		in_function = in_function || ins->opcode == SPV_FUNCTION;
		uint32_t count;
		const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
		for (uint32_t k = 0; in_function && k < count; k++) {
			if (!xsdk_xsc_literal_operand(ins->opcode, k) &&
				!check_builtin_use(x, m, model == MODEL_FRAGMENT, ins, ops[k]))
				return false;
		}
	}
	return true;
}

// ---- arrays, matrices and blocks between stages ----

enum {
	// More locations than either stage has: 16 interpolators, and as many vertex inputs as Vulkan 1.0 promises.
	MAX_PARTS = 32,
	// The most vectors a local array or struct is taken apart into, past any the GPU's 64 registers hold at once.
	MAX_LOCAL_PARTS = 512,
	OP_COPY_OBJECT = 83,
	OP_COPY_LOGICAL = 400,
};

// The type instruction of an array, a matrix or a struct, NULL for another type.
static const XscInstr *aggregate(const XscModule *m, uint32_t type)
{
	const XscInstr *const t = xsdk_xsc_by_result(m, type);
	const bool parts =
		t && (t->opcode == SPV_TYPE_ARRAY || t->opcode == SPV_TYPE_MATRIX || t->opcode == SPV_TYPE_STRUCT);
	return parts ? t : NULL;
}

// An aggregate's members, elements or columns, and the type of one.
static uint32_t member_count(const XscModule *m, const XscInstr *t)
{
	if (t->opcode == SPV_TYPE_STRUCT)
		return xsdk_xsc_operand_count(t);
	if (t->opcode == SPV_TYPE_MATRIX)
		return xsdk_xsc_operand(t, 1);
	const XscInstr *const length = xsdk_xsc_by_result(m, xsdk_xsc_operand(t, 1));
	return length && length->opcode == SPV_CONSTANT ? xsdk_xsc_operand(length, 0) : 0;
}

static uint32_t member_type(const XscInstr *t, uint32_t i)
{
	return xsdk_xsc_operand(t, t->opcode == SPV_TYPE_STRUCT ? i : 0);
}

// The vectors and scalars a type holds, a location each (Vulkan 1.0, "Location Assignment"); past MAX_LOCAL_PARTS, or
// of a type with a member of none, more than MAX_LOCAL_PARTS.
static uint32_t part_count(const XscModule *m, uint32_t type)
{
	const XscInstr *const t = aggregate(m, type);
	const uint32_t members = t ? member_count(m, t) : 0;
	uint32_t count = !t ? 1 : members ? 0 : MAX_LOCAL_PARTS + 1;
	for (uint32_t i = 0; i < members && count <= MAX_LOCAL_PARTS; i++)
		count += part_count(m, member_type(t, i));
	return count;
}

const XscSplit *xsdk_xsc_split_of(const XscModule *m, uint32_t var)
{
	for (size_t i = 0; i < m->split_count; i++) {
		if (m->splits[i].var == var)
			return &m->splits[i];
	}
	return NULL;
}

bool xsdk_xsc_split_part(const XscModule *m, XscPart *part, int64_t index)
{
	const XscInstr *const t = aggregate(m, part->type);
	if (!t || index < 0 || index >= member_count(m, t))
		return false;
	for (uint32_t i = 0; i < index; i++)
		part->var += part_count(m, member_type(t, i));
	part->type = member_type(t, (uint32_t)index);
	return true;
}

bool xsdk_xsc_is_aggregate(const XscModule *m, uint32_t type)
{
	return aggregate(m, type) != NULL;
}

typedef struct {
	Xsc *x;
	XscModule *m;
	XscInstr *out;
	size_t count;
	size_t capacity;
	uint32_t next_id;
	// The part each id of the module points at, its var 0 for none.
	XscPart *parts;
	// The value that stands for an id, 0 for itself.
	uint32_t *stands;
} Splitter;

static bool put(Splitter *s, XscInstr ins)
{
	if (!xsdk_xsc_room(s->x, &s->out, s->count, &s->capacity, sizeof *s->out))
		return false;
	s->out[s->count++] = ins;
	return true;
}

// An instruction of these words after its opcode's; type and id 0 for one without a result.
static bool put_words(Splitter *s, uint32_t opcode, uint32_t type, uint32_t id, const uint32_t *operands, uint32_t n)
{
	const uint32_t skip = (type != 0) + (id != 0);
	uint32_t *const words = xsdk_xsc_alloc(s->x, ((size_t)n + skip + 1) * sizeof *words);
	if (!words)
		return false;
	if (type)
		words[0] = type;
	if (id)
		words[skip - 1] = id;
	memcpy(words + skip, operands, n * sizeof *operands);
	return put(s, (XscInstr){ opcode, type, id, words, n + skip });
}

static bool put_name(Splitter *s, uint32_t id, const char *name)
{
	uint32_t words[1 + (NAME_BYTES + 3) / 4] = { id };
	const size_t length = strlen(name);
	for (size_t i = 0; i < length; i++)
		words[1 + i / 4] |= (uint32_t)(uint8_t)name[i] << 8 * (i % 4);
	return put_words(s, SPV_NAME, 0, 0, words, (uint32_t)(2 + length / 4));
}

// A pointer type to a part, the module's or one made.
static bool pointer_type(Splitter *s, uint32_t storage, uint32_t type, uint32_t *id)
{
	for (size_t i = 0; i < s->count; i++) {
		const XscInstr *const t = &s->out[i];
		if (t->opcode == SPV_TYPE_POINTER && xsdk_xsc_operand(t, 0) == storage && xsdk_xsc_operand(t, 1) == type) {
			*id = t->result_id;
			return true;
		}
	}
	*id = s->next_id++;
	return put_words(s, SPV_TYPE_POINTER, 0, *id, (const uint32_t[]){ storage, type }, 2);
}

// The variables of a part and of what it holds, their ids from *id and their locations from *location, or from a
// struct member's own; flat if the whole is, or the block's member.
static bool put_variables(
	Splitter *s, uint32_t storage, uint32_t type, const char *name, bool flat, uint32_t *id, int64_t *location)
{
	const XscInstr *const t = aggregate(s->m, type);
	if (!t) {
		uint32_t pointer;
		if (!pointer_type(s, storage, type, &pointer) || !put_words(s, SPV_VARIABLE, pointer, *id, &storage, 1) ||
			!put_name(s, *id, name) ||
			!put_words(s, SPV_DECORATE, 0, 0, (const uint32_t[]){ *id, SPV_DEC_LOCATION, (uint32_t)*location }, 3) ||
			(flat && !put_words(s, SPV_DECORATE, 0, 0, (const uint32_t[]){ *id, SPV_DEC_FLAT }, 2)))
			return false;
		(*id)++;
		(*location)++;
		return true;
	}
	for (uint32_t i = 0; i < member_count(s->m, t); i++) {
		char part[NAME_BYTES];
		const bool block = t->opcode == SPV_TYPE_STRUCT;
		const char *const member = block ? xsdk_xsc_member_name(s->m, type, i) : NULL;
		if (member)
			(void)snprintf(part, sizeof part, "%s.%s", name, member);
		else
			(void)snprintf(part, sizeof part, "%s[%u]", name, (unsigned)i);
		if (block)
			*location = member_arg(s->m, type, i, SPV_DEC_LOCATION, *location);
		const bool flat_part = flat || (block && xsdk_xsc_member_decoration(s->m, type, i, SPV_DEC_FLAT));
		if (!put_variables(s, storage, member_type(t, i), part, flat_part, id, location))
			return false;
	}
	return true;
}

// Whether a variable is an input or output of one stage to or from another that holds more than a vector: not a
// built-in or gl_PerVertex, nor one of HLSL's with a semantic, whose matrices take an interpolator a column
// (add_varying).
static bool splits(const XscModule *m, const XscInstr *var, uint32_t *type)
{
	const uint32_t storage = xsdk_xsc_operand(var, 0);
	const XscInstr *const pointer = xsdk_xsc_by_result(m, var->result_type);
	if (var->opcode != SPV_VARIABLE || (storage != SC_INPUT && storage != SC_OUTPUT) || !pointer ||
		pointer->opcode != SPV_TYPE_POINTER || xsdk_xsc_decoration(m, var->result_id, SPV_DEC_BUILTIN) ||
		xsdk_xsc_decoration(m, var->result_id, SPV_DEC_USER_SEMANTIC))
		return false;
	*type = xsdk_xsc_operand(pointer, 1);
	for (size_t i = 0; i < m->member_decoration_count; i++) {
		if (m->member_decorations[i].target == *type && m->member_decorations[i].decoration == SPV_DEC_BUILTIN)
			return false;
	}
	return aggregate(m, *type) != NULL;
}

// Whether a variable, or a member of the block it holds, begins past its location's first component.
static bool at_component(const XscModule *m, uint32_t var, uint32_t type)
{
	bool found = xsdk_xsc_decoration_arg(xsdk_xsc_decoration(m, var, SPV_DEC_COMPONENT), 0) != 0;
	const XscInstr *t = aggregate(m, type);
	while (t && t->opcode == SPV_TYPE_ARRAY) {
		type = member_type(t, 0);
		t = aggregate(m, type);
	}
	for (uint32_t i = 0; t && i < member_count(m, t); i++)
		found = found || member_arg(m, type, i, SPV_DEC_COMPONENT, 0) != 0;
	return found;
}

static bool split_variable(Splitter *s, const XscInstr *var, uint32_t type)
{
	const uint32_t count = part_count(s->m, type);
	const char *const name = xsdk_xsc_name(s->m, var->result_id, "");
	if (count > MAX_PARTS)
		return xsdk_xsc_fail(s->x, XSDK_XSC_REFUSED, "%s: more than %d locations, or none", name, MAX_PARTS);
	if (at_component(s->m, var->result_id, type))
		return xsdk_xsc_fail(s->x, XSDK_XSC_REFUSED, "%s at a component of its location but the first (v1)", name);
	uint32_t id = s->next_id;
	s->next_id += count;
	s->parts[var->result_id] = (XscPart){ id, type };
	s->m->splits[s->m->split_count++] = (XscSplit){ var->result_id, { id, type }, xsdk_xsc_operand(var, 0), count };
	int64_t location = xsdk_xsc_decoration_arg(xsdk_xsc_decoration(s->m, var->result_id, SPV_DEC_LOCATION), 0);
	const bool flat = xsdk_xsc_decoration(s->m, var->result_id, SPV_DEC_FLAT) != NULL;
	return put_variables(s, xsdk_xsc_operand(var, 0), type, name, flat, &id, &location);
}

// A chain into a split variable: the part it points at stands for it, a component of one through a chain of its own.
// One at a run-time index stays, for the unroller to work out.
static bool split_chain(Splitter *s, const XscInstr *ins, XscPart part)
{
	const uint32_t count = xsdk_xsc_operand_count(ins);
	uint32_t i = 1;
	for (; i < count && aggregate(s->m, part.type); i++) {
		const XscInstr *const index = xsdk_xsc_by_result(s->m, xsdk_xsc_operand(ins, i));
		if (!index || index->opcode != SPV_CONSTANT) {
			if (xsdk_xsc_split_of(s->m, xsdk_xsc_operand(ins, 0)))
				return put(s, *ins);
			return xsdk_xsc_fail(s->x, XSDK_XSC_REFUSED, "a run-time index into part of an array or a struct (v1)");
		}
		if (!xsdk_xsc_split_part(s->m, &part, xsdk_xsc_operand(index, 0)))
			return xsdk_xsc_fail(s->x, XSDK_XSC_MALFORMED, "%%%u indexes past its type", (unsigned)ins->result_id);
	}
	if (i == count) {
		s->parts[ins->result_id] = part;
		return true;
	}
	return put_words(s, SPV_ACCESS_CHAIN, ins->result_type, ins->result_id,
		(const uint32_t[]){ part.var, xsdk_xsc_operand(ins, i) }, 2);
}

// A part loaded whole: each vector it holds, then a construct of them, up to value.
static bool load_part(Splitter *s, uint32_t type, uint32_t *var, uint32_t value)
{
	const XscInstr *const t = aggregate(s->m, type);
	if (!t)
		return put_words(s, SPV_LOAD, type, value, (const uint32_t[]){ (*var)++ }, 1);
	uint32_t members[MAX_PARTS];
	const uint32_t count = member_count(s->m, t);
	for (uint32_t i = 0; i < count; i++) {
		members[i] = s->next_id++;
		if (!load_part(s, member_type(t, i), var, members[i]))
			return false;
	}
	return put_words(s, SPV_COMPOSITE_CONSTRUCT, type, value, members, count);
}

static bool store_part(Splitter *s, uint32_t type, uint32_t *var, uint32_t value)
{
	const XscInstr *const t = aggregate(s->m, type);
	if (!t)
		return put_words(s, SPV_STORE, 0, 0, (const uint32_t[]){ (*var)++, value }, 2);
	for (uint32_t i = 0; i < member_count(s->m, t); i++) {
		const uint32_t member = s->next_id++;
		if (!put_words(s, SPV_COMPOSITE_EXTRACT, member_type(t, i), member, (const uint32_t[]){ value, i }, 2) ||
			!store_part(s, member_type(t, i), var, member))
			return false;
	}
	return true;
}

static bool split_instruction(Splitter *s, const XscInstr *ins, bool in_function)
{
	const uint32_t limit = s->m->id_limit;
	const uint32_t base = xsdk_xsc_operand(ins, 0);
	XscPart part = base < limit ? s->parts[base] : (XscPart){ 0 };
	uint32_t type;
	if (splits(s->m, ins, &type))
		return split_variable(s, ins, type);
	if (!in_function)
		return put(s, *ins);
	if (part.var && (ins->opcode == SPV_ACCESS_CHAIN || ins->opcode == SPV_IN_BOUNDS_ACCESS_CHAIN))
		return split_chain(s, ins, part);
	if (part.var && ins->opcode == SPV_LOAD)
		return load_part(s, part.type, &part.var, ins->result_id);
	if (part.var && ins->opcode == SPV_STORE)
		return store_part(s, part.type, &part.var, xsdk_xsc_operand(ins, 1));
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	for (uint32_t k = 0; k < count; k++) {
		char name[16];
		if (!xsdk_xsc_literal_operand(ins->opcode, k) && ops[k] < limit && s->parts[ops[k]].var)
			return xsdk_xsc_fail(s->x, XSDK_XSC_REFUSED, "%s of an array, matrix or block between stages (v1)",
				xsdk_xsc_op_name(ins->opcode, name, sizeof name));
	}
	return put(s, *ins);
}

static uint32_t stand_in(const Splitter *s, uint32_t id)
{
	while (id < s->m->id_limit && s->stands[id])
		id = s->stands[id];
	return id;
}

// An extract from an array, matrix or struct the module makes whole is the member it was made of, or a component of it.
static bool find_member(Splitter *s, XscInstr *ins)
{
	const uint32_t count = xsdk_xsc_operand_count(ins);
	uint32_t value = stand_in(s, xsdk_xsc_operand(ins, 0));
	uint32_t k = 1;
	for (; k < count; k++) {
		const XscInstr *const whole = xsdk_xsc_by_result(s->m, value);
		const uint32_t member = xsdk_xsc_operand(ins, k);
		if (!whole || (whole->opcode != SPV_COMPOSITE_CONSTRUCT && whole->opcode != SPV_CONSTANT_COMPOSITE) ||
			!aggregate(s->m, whole->result_type) || member >= xsdk_xsc_operand_count(whole))
			break;
		value = stand_in(s, xsdk_xsc_operand(whole, member));
	}
	if (k == count)
		s->stands[ins->result_id] = value;
	if (k == 1 || k == count)
		return true;
	uint32_t *const words = xsdk_xsc_alloc(s->x, ((size_t)count - k + 3) * sizeof *words);
	if (!words)
		return false;
	words[0] = ins->result_type;
	words[1] = ins->result_id;
	words[2] = value;
	for (uint32_t i = k; i < count; i++)
		words[3 + i - k] = xsdk_xsc_operand(ins, i);
	*ins = (XscInstr){ SPV_COMPOSITE_EXTRACT, ins->result_type, ins->result_id, words, count - k + 3 };
	return true;
}

// Each id through what stands for it, the instructions another value stands for gone.
static bool replace_members(Splitter *s)
{
	XscModule *const m = s->m;
	size_t kept = 0;
	bool in_function = false;
	for (size_t i = 0; i < m->instr_count; i++) {
		XscInstr ins = m->instrs[i];
		if (ins.result_id && s->stands[ins.result_id])
			continue;
		in_function = in_function || ins.opcode == SPV_FUNCTION;
		uint32_t count;
		const uint32_t *const ops = xsdk_xsc_operands(&ins, &count);
		uint32_t *words = NULL;
		for (uint32_t k = 0; in_function && k < count; k++) {
			const uint32_t id = xsdk_xsc_literal_operand(ins.opcode, k) ? ops[k] : stand_in(s, ops[k]);
			if (id == ops[k])
				continue;
			if (!words) {
				words = xsdk_xsc_alloc(s->x, ins.word_count * sizeof *words);
				if (!words)
					return false;
				memcpy(words, ins.words, ins.word_count * sizeof *words);
			}
			words[(size_t)(ops - ins.words) + k] = id;
		}
		if (words)
			ins.words = words;
		m->instrs[kept++] = ins;
	}
	m->instr_count = kept;
	return xsdk_xsc_spirv_index(s->x, m);
}

bool xsdk_xsc_split_varyings(Xsc *x, XscModule *m)
{
	size_t count = 0;
	uint32_t type;
	for (size_t i = 0; i < m->instr_count; i++)
		count += splits(m, &m->instrs[i], &type);
	if (!count)
		return true;
	Splitter s = { .x = x, .m = m, .next_id = m->id_limit };
	s.parts = xsdk_xsc_alloc(x, (size_t)m->id_limit * sizeof *s.parts);
	m->splits = xsdk_xsc_alloc(x, count * sizeof *m->splits);
	if (!s.parts || !m->splits)
		return false;
	bool in_function = false;
	for (size_t i = 0; i < m->instr_count; i++) {
		in_function = in_function || m->instrs[i].opcode == SPV_FUNCTION;
		if (!split_instruction(&s, &m->instrs[i], in_function))
			return false;
	}
	m->instrs = s.out;
	m->instr_count = s.count;
	m->bound = s.next_id;
	if (!xsdk_xsc_spirv_index(x, m))
		return false;
	s.stands = xsdk_xsc_alloc(x, (size_t)m->id_limit * sizeof *s.stands);
	if (!s.stands)
		return false;
	for (size_t i = 0; i < m->instr_count; i++) {
		if (m->instrs[i].opcode == SPV_COMPOSITE_EXTRACT && !find_member(&s, &m->instrs[i]))
			return false;
	}
	return replace_members(&s);
}

// ---- arrays, structs and matrices of the shader's own ----

enum {
	MAX_COLUMNS = 4,
};

// A value taken apart: the ids it holds, count of them from first on in Taker.ids, an array's or a struct's vectors,
// scalars and matrices, or a matrix's columns; its type, 0 for one of the module's; and whether its columns are still
// to be taken from it, just after what makes it.
typedef struct {
	size_t first;
	uint32_t count;
	uint32_t type;
	bool late;
} Held;

// A Phi taken apart into those from at on, whose operands are filled in once every value has been.
typedef struct {
	size_t at;
	const XscInstr *phi;
} TakenPhi;

typedef struct {
	Splitter s;
	// By id, the module's and those made.
	Held *held;
	size_t held_limit;
	uint32_t *ids;
	size_t id_count;
	size_t id_capacity;
	// The types and constants made, for before the functions, and the matrices to build after a block's Phis.
	XscInstr *minted;
	size_t minted_count;
	size_t minted_capacity;
	XscInstr *after;
	size_t after_count;
	size_t after_capacity;
	TakenPhi *phis;
	size_t phi_count;
	size_t phi_capacity;
	// The locals to take apart, and the constant each array kept whole holds.
	bool *taken;
	uint32_t *kept;
} Taker;

// Where an array, a struct or a matrix is: its variables from var on, or a chain, count ids of path its base and
// indices, by_columns if it points into a split variable, whose matrices are held so.
typedef struct {
	uint32_t var;
	uint32_t *path;
	uint32_t count;
	uint32_t storage;
	bool by_columns;
} Place;

static bool is_whole(const XscModule *m, uint32_t type)
{
	const XscInstr *const t = aggregate(m, type);
	return t && t->opcode != SPV_TYPE_MATRIX;
}

static bool is_matrix(const XscModule *m, uint32_t type)
{
	const XscInstr *const t = aggregate(m, type);
	return t && t->opcode == SPV_TYPE_MATRIX;
}

// The vectors, scalars and matrices an array's or a struct's value holds, 1 for any other type's.
static uint32_t value_count(const XscModule *m, uint32_t type)
{
	if (!is_whole(m, type))
		return 1;
	const XscInstr *const t = aggregate(m, type);
	uint32_t count = 0;
	for (uint32_t i = 0; i < member_count(m, t); i++)
		count += value_count(m, member_type(t, i));
	return count;
}

static bool hold(Taker *t, uint32_t id, uint32_t type, const uint32_t *ids, uint32_t count)
{
	while (id >= t->held_limit) {
		const size_t limit = 2 * (size_t)id + 1;
		Held *const held = xsdk_xsc_alloc(t->s.x, limit * sizeof *held);
		if (!held)
			return false;
		memcpy(held, t->held, t->held_limit * sizeof *held);
		t->held = held;
		t->held_limit = limit;
	}
	t->held[id] = (Held){ t->id_count, count, type, false };
	for (uint32_t i = 0; i < count; i++) {
		if (!xsdk_xsc_room(t->s.x, &t->ids, t->id_count, &t->id_capacity, sizeof *t->ids))
			return false;
		t->ids[t->id_count++] = ids[i];
	}
	return true;
}

static Held held_of(const Taker *t, uint32_t id)
{
	return id < t->held_limit ? t->held[id] : (Held){ 0 };
}

static uint32_t type_of(const Taker *t, uint32_t id)
{
	const XscInstr *const made = xsdk_xsc_by_result(t->s.m, id);
	return made ? made->result_type : held_of(t, id).type;
}

// An instruction made before the functions, a type or a constant.
static bool mint(Taker *t, uint32_t opcode, uint32_t type, const uint32_t *operands, uint32_t count, uint32_t *id)
{
	Splitter list = t->s;
	list.out = t->minted;
	list.count = t->minted_count;
	list.capacity = t->minted_capacity;
	*id = t->s.next_id++;
	const bool ok = put_words(&list, opcode, type, *id, operands, count);
	t->minted = list.out;
	t->minted_count = list.count;
	t->minted_capacity = list.capacity;
	return ok;
}

static bool is_same(const XscInstr *ins, uint32_t opcode, uint32_t type, const uint32_t *operands, uint32_t count)
{
	bool same = ins->opcode == opcode && ins->result_type == type && xsdk_xsc_operand_count(ins) == count;
	for (uint32_t k = 0; same && k < count; k++)
		same = xsdk_xsc_operand(ins, k) == operands[k];
	return same;
}

// A type or a constant of an opcode, type and operands: the module's, or one made.
static bool make(Taker *t, uint32_t opcode, uint32_t type, const uint32_t *operands, uint32_t count, uint32_t *id)
{
	const XscModule *const m = t->s.m;
	for (size_t i = 0; i < m->instr_count && m->instrs[i].opcode != SPV_FUNCTION; i++) {
		if (is_same(&m->instrs[i], opcode, type, operands, count)) {
			*id = m->instrs[i].result_id;
			return true;
		}
	}
	for (size_t i = 0; i < t->minted_count; i++) {
		if (is_same(&t->minted[i], opcode, type, operands, count)) {
			*id = t->minted[i].result_id;
			return true;
		}
	}
	return mint(t, opcode, type, operands, count, id);
}

static bool index_constant(Taker *t, uint32_t index, uint32_t *id)
{
	uint32_t type;
	return make(t, SPV_TYPE_INT, 0, (const uint32_t[]){ 32, 1 }, 2, &type) &&
		make(t, SPV_CONSTANT, type, &index, 1, id);
}

// The zero of a scalar, vector or matrix type, which an undefined value may be too.
static bool zero_of(Taker *t, uint32_t type, uint32_t *id)
{
	const XscInstr *const made = xsdk_xsc_by_result(t->s.m, type);
	const uint32_t opcode = made ? made->opcode : 0;
	const uint32_t count = opcode == SPV_TYPE_VECTOR || opcode == SPV_TYPE_MATRIX ? xsdk_xsc_operand(made, 1) : 0;
	uint32_t lanes[MAX_COLUMNS];
	if (opcode == SPV_TYPE_BOOL)
		return make(t, SPV_CONSTANT_FALSE, type, NULL, 0, id);
	if (opcode == SPV_TYPE_FLOAT || opcode == SPV_TYPE_INT)
		return make(t, SPV_CONSTANT, type, (const uint32_t[]){ 0 }, 1, id);
	if (!count || count > MAX_COLUMNS || !zero_of(t, xsdk_xsc_operand(made, 0), &lanes[0]))
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_REFUSED, "an undefined value of type %%%u (v1)", (unsigned)type);
	for (uint32_t i = 1; i < count; i++)
		lanes[i] = lanes[0];
	return make(t, SPV_CONSTANT_COMPOSITE, type, lanes, count, id);
}

// The ids an array's or a struct's value holds, or a vector's, scalar's or matrix's own, to *out on.
static bool take_value(Taker *t, uint32_t type, uint32_t id, uint32_t **out)
{
	if (!is_whole(t->s.m, type)) {
		*(*out)++ = stand_in(&t->s, id);
		return true;
	}
	const Held held = held_of(t, id);
	if (held.count) {
		memcpy(*out, &t->ids[held.first], held.count * sizeof **out);
		*out += held.count;
		return true;
	}
	const XscInstr *const made = xsdk_xsc_by_result(t->s.m, id);
	const XscInstr *const shape = aggregate(t->s.m, type);
	const uint32_t count = member_count(t->s.m, shape);
	const uint32_t opcode = made ? made->opcode : 0;
	const bool zero = opcode == SPV_UNDEF || opcode == SPV_CONSTANT_NULL;
	char name[16];
	if (!zero && (opcode != SPV_CONSTANT_COMPOSITE || xsdk_xsc_operand_count(made) != count))
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_REFUSED, "an array or a struct that %s makes (v1)",
			xsdk_xsc_op_name(opcode, name, sizeof name));
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t of = member_type(shape, i);
		uint32_t member = id;
		if ((zero && !is_whole(t->s.m, of) && !zero_of(t, of, &member)) ||
			!take_value(t, of, zero ? member : xsdk_xsc_operand(made, i), out))
			return false;
	}
	return true;
}

// The same in memory of its own, or room for them with no id; NULL with the error set for more than a local may hold.
static uint32_t *values_of(Taker *t, uint32_t type, uint32_t id, uint32_t *count)
{
	if (id && type_of(t, id) != type) {
		xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "%%%u: not of type %%%u", (unsigned)id, (unsigned)type);
		return NULL;
	}
	if (part_count(t->s.m, type) > MAX_LOCAL_PARTS) {
		xsdk_xsc_fail(t->s.x, XSDK_XSC_REFUSED, "%%%u: an array or a struct of more than %d vectors (v1)", (unsigned)id,
			MAX_LOCAL_PARTS);
		return NULL;
	}
	*count = value_count(t->s.m, type);
	uint32_t *const ids = xsdk_xsc_alloc(t->s.x, *count * sizeof *ids);
	uint32_t *out = ids;
	return ids && id && !take_value(t, type, id, &out) ? NULL : ids;
}

static uint32_t column_count(Taker *t, uint32_t type)
{
	const uint32_t count = member_count(t->s.m, aggregate(t->s.m, type));
	if (count && count <= MAX_COLUMNS)
		return count;
	xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "a matrix of %u columns", (unsigned)count);
	return 0;
}

// A matrix's columns, count of them: what it's made of, or each taken from it, just after what makes it.
static bool take_columns(Taker *t, uint32_t type, uint32_t matrix, uint32_t *columns, uint32_t *count)
{
	matrix = stand_in(&t->s, matrix);
	*count = column_count(t, type);
	const Held held = held_of(t, matrix);
	const XscInstr *const made = xsdk_xsc_by_result(t->s.m, matrix);
	const uint32_t opcode = made ? made->opcode : 0;
	if (!*count)
		return false;
	if (type_of(t, matrix) != type)
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "%%%u: not of type %%%u", (unsigned)matrix, (unsigned)type);
	if (held.count) {
		memcpy(columns, &t->ids[held.first], *count * sizeof *columns);
		return true;
	}
	if (opcode == SPV_CONSTANT_COMPOSITE && xsdk_xsc_operand_count(made) == *count) {
		for (uint32_t c = 0; c < *count; c++)
			columns[c] = xsdk_xsc_operand(made, c);
		return true;
	}
	if (opcode == SPV_UNDEF || opcode == SPV_CONSTANT_NULL) {
		for (uint32_t c = 0; c < *count; c++) {
			if (!zero_of(t, member_type(aggregate(t->s.m, type), 0), &columns[c]))
				return false;
		}
		return true;
	}
	for (uint32_t c = 0; c < *count; c++)
		columns[c] = t->s.next_id++;
	if (!hold(t, matrix, type, columns, *count))
		return false;
	t->held[matrix].late = true;
	return true;
}

static bool put_matrix(Taker *t, uint32_t type, uint32_t id, const uint32_t *columns, uint32_t count)
{
	return put_words(&t->s, SPV_COMPOSITE_CONSTRUCT, type, id, columns, count) && hold(t, id, type, columns, count);
}

// ---- a local's or a block's array, struct or matrix loaded and stored ----

static bool enter_member(Taker *t, Place *p, uint32_t i)
{
	return p->var || index_constant(t, i, &p->path[p->count++]);
}

static void leave_member(Place *p)
{
	p->count -= !p->var;
}

// The pointer to the vector, scalar or matrix a place has come to.
static bool place_pointer(Taker *t, Place *p, uint32_t type, uint32_t *id)
{
	if (p->var) {
		*id = p->var++;
		return true;
	}
	uint32_t pointer;
	if (!make(t, SPV_TYPE_POINTER, 0, (const uint32_t[]){ p->storage, type }, 2, &pointer))
		return false;
	*id = t->s.next_id++;
	return put_words(&t->s, SPV_ACCESS_CHAIN, pointer, *id, p->path, p->count);
}

static bool load_value(Taker *t, Place *p, uint32_t type, uint32_t id)
{
	uint32_t from, columns[MAX_COLUMNS];
	if (!is_matrix(t->s.m, type) || !p->by_columns)
		return place_pointer(t, p, type, &from) && put_words(&t->s, SPV_LOAD, type, id, &from, 1) &&
			hold(t, id, type, NULL, 0);
	const uint32_t count = column_count(t, type);
	const uint32_t column = member_type(aggregate(t->s.m, type), 0);
	for (uint32_t c = 0; c < count; c++) {
		columns[c] = t->s.next_id++;
		if (!enter_member(t, p, c) || !load_value(t, p, column, columns[c]))
			return false;
		leave_member(p);
	}
	return count && put_matrix(t, type, id, columns, count);
}

static bool load_whole(Taker *t, Place *p, uint32_t type, uint32_t **out)
{
	const XscInstr *const shape = aggregate(t->s.m, type);
	if (!is_whole(t->s.m, type)) {
		*(*out)++ = t->s.next_id++;
		return load_value(t, p, type, (*out)[-1]);
	}
	for (uint32_t i = 0; i < member_count(t->s.m, shape); i++) {
		if (!enter_member(t, p, i) || !load_whole(t, p, member_type(shape, i), out))
			return false;
		leave_member(p);
	}
	return true;
}

static bool store_whole(Taker *t, Place *p, uint32_t type, const uint32_t **values)
{
	const XscInstr *const shape = aggregate(t->s.m, type);
	uint32_t columns[MAX_COLUMNS];
	const uint32_t *members = columns;
	uint32_t to, count = 0;
	if (!shape)
		return place_pointer(t, p, type, &to) &&
			put_words(&t->s, SPV_STORE, 0, 0, (const uint32_t[]){ to, *(*values)++ }, 2);
	const bool matrix = is_matrix(t->s.m, type);
	if (matrix && !take_columns(t, type, *(*values)++, columns, &count))
		return false;
	for (uint32_t i = 0; i < (matrix ? count : member_count(t->s.m, shape)); i++) {
		if (!enter_member(t, p, i) || !store_whole(t, p, member_type(shape, i), matrix ? &members : values))
			return false;
		leave_member(p);
	}
	return true;
}

static bool is_chain(const XscInstr *ins)
{
	return ins && (ins->opcode == SPV_ACCESS_CHAIN || ins->opcode == SPV_IN_BOUNDS_ACCESS_CHAIN);
}

// The variable a pointer's chains start from, and with it all their indices, count of them.
static uint32_t chain_root(const XscModule *m, uint32_t pointer, uint32_t *count)
{
	*count = 1;
	for (const XscInstr *made = xsdk_xsc_by_result(m, pointer); is_chain(made); made = xsdk_xsc_by_result(m, pointer)) {
		*count += xsdk_xsc_operand_count(made) - 1;
		pointer = xsdk_xsc_operand(made, 0);
	}
	return pointer;
}

// That variable and those indices, with room for more past them.
static uint32_t *chain_path(Taker *t, uint32_t pointer, uint32_t more, uint32_t *count)
{
	const uint32_t root = chain_root(t->s.m, pointer, count);
	uint32_t *const path = xsdk_xsc_alloc(t->s.x, ((size_t)*count + more) * sizeof *path);
	if (!path)
		return NULL;
	path[0] = root;
	uint32_t at = *count;
	for (const XscInstr *made = xsdk_xsc_by_result(t->s.m, pointer); is_chain(made);
		made = xsdk_xsc_by_result(t->s.m, xsdk_xsc_operand(made, 0))) {
		for (uint32_t k = xsdk_xsc_operand_count(made); k-- > 1;)
			path[--at] = xsdk_xsc_operand(made, k);
	}
	return path;
}

// Whether a pointer is into a split variable at an index the unroller is to work out.
static bool is_open(const Taker *t, uint32_t pointer)
{
	uint32_t count;
	const uint32_t root = chain_root(t->s.m, pointer, &count);
	return root != pointer && xsdk_xsc_split_of(t->s.m, root);
}

// Where a pointer to a type points: a part's variables, or a chain, with room for indices as deep as a type nests.
static bool place_of(Taker *t, uint32_t pointer, uint32_t type, Place *p)
{
	const XscModule *const m = t->s.m;
	const XscInstr *const made = xsdk_xsc_by_result(m, pointer);
	const XscInstr *const to = made ? xsdk_xsc_by_result(m, made->result_type) : NULL;
	const XscPart *const part = &t->s.parts[pointer];
	if (part->var ? part->type != type : !to || to->opcode != SPV_TYPE_POINTER || xsdk_xsc_operand(to, 1) != type)
		return xsdk_xsc_fail(
			t->s.x, XSDK_XSC_MALFORMED, "%%%u: no pointer to type %%%u", (unsigned)pointer, (unsigned)type);
	*p = (Place){ .var = part->var, .by_columns = true };
	if (p->var)
		return true;
	p->by_columns = is_open(t, pointer);
	p->storage = xsdk_xsc_operand(to, 0);
	p->path = chain_path(t, pointer, MAX_LOCAL_PARTS, &p->count);
	return p->path != NULL;
}

static bool take_load(Taker *t, const XscInstr *ins)
{
	const uint32_t from = xsdk_xsc_operand(ins, 0);
	const uint32_t type = ins->result_type;
	const bool whole = is_whole(t->s.m, type);
	uint32_t count;
	Place p;
	if (!whole && !t->s.parts[from].var && !(is_matrix(t->s.m, type) && is_open(t, from)))
		return put(&t->s, *ins);
	uint32_t *const ids = values_of(t, type, t->kept[from], &count);
	uint32_t *out = ids;
	if (!ids)
		return false;
	if (t->kept[from])
		return hold(t, ins->result_id, type, ids, count);
	if (!place_of(t, from, type, &p))
		return false;
	return whole ? load_whole(t, &p, type, &out) && hold(t, ins->result_id, type, ids, count)
				 : load_value(t, &p, type, ins->result_id);
}

static bool take_store(Taker *t, const XscInstr *ins)
{
	const uint32_t to = xsdk_xsc_operand(ins, 0);
	const uint32_t value = xsdk_xsc_operand(ins, 1);
	const uint32_t type = type_of(t, value);
	uint32_t count;
	Place p;
	const bool part = t->s.parts[to].var != 0;
	if (t->kept[to] || (!part && !is_whole(t->s.m, type) && !(is_matrix(t->s.m, type) && is_open(t, to))))
		return put(&t->s, *ins);
	if (!part && !is_open(t, to))
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_REFUSED, "a store of an array or a struct to %%%u (v1)", (unsigned)to);
	const uint32_t *values = values_of(t, type, value, &count);
	return values && place_of(t, to, type, &p) && store_whole(t, &p, type, &values);
}

// ---- values taken apart ----

// Steps into member index of a type, past the values of those before it.
static bool step_value(Taker *t, uint32_t *type, uint32_t index, uint32_t *at)
{
	const XscInstr *const shape = aggregate(t->s.m, *type);
	if (!shape || index >= member_count(t->s.m, shape))
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "index %u past type %%%u", (unsigned)index, (unsigned)*type);
	for (uint32_t i = 0; at && i < index; i++)
		*at += value_count(t->s.m, member_type(shape, i));
	*type = member_type(shape, index);
	return true;
}

// Whether the pass follows what an array's or a struct's value holds.
static bool follows(const Taker *t, uint32_t id)
{
	const XscInstr *const made = xsdk_xsc_by_result(t->s.m, id);
	const uint32_t opcode = made ? made->opcode : 0;
	return held_of(t, id).count || opcode == SPV_CONSTANT_COMPOSITE || opcode == SPV_CONSTANT_NULL ||
		opcode == SPV_UNDEF;
}

static bool take_extract(Taker *t, const XscInstr *ins)
{
	const uint32_t from = xsdk_xsc_operand(ins, 0);
	const uint32_t count = xsdk_xsc_operand_count(ins);
	uint32_t type = type_of(t, from);
	uint32_t value = stand_in(&t->s, from);
	uint32_t i = 1, at = 0, held, columns[MAX_COLUMNS];
	if (is_whole(t->s.m, type)) {
		if (!follows(t, from))
			return put(&t->s, *ins);
		const uint32_t *const ids = values_of(t, type, from, &held);
		if (!ids)
			return false;
		for (; i < count && is_whole(t->s.m, type); i++) {
			if (!step_value(t, &type, xsdk_xsc_operand(ins, i), &at))
				return false;
		}
		if (is_whole(t->s.m, type))
			return hold(t, ins->result_id, type, ids + at, value_count(t->s.m, type));
		value = ids[at];
	}
	const XscInstr *const made = xsdk_xsc_by_result(t->s.m, value);
	const bool constant = made && made->opcode == SPV_CONSTANT_COMPOSITE;
	if (i < count && is_matrix(t->s.m, type)) {
		if (count == 2 && value == from && !constant && !held_of(t, value).count)
			return put(&t->s, *ins);
		const uint32_t column = xsdk_xsc_operand(ins, i++);
		if (!take_columns(t, type, value, columns, &held) || !step_value(t, &type, column, NULL))
			return false;
		value = columns[column];
	}
	if (i == count) {
		t->s.stands[ins->result_id] = value;
		return true;
	}
	if (i + 1 < count)
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "%%%u indexes past its type", (unsigned)ins->result_id);
	return put_words(&t->s, SPV_COMPOSITE_EXTRACT, ins->result_type, ins->result_id,
		(const uint32_t[]){ value, xsdk_xsc_operand(ins, i) }, 2);
}

// value, a vector, scalar or matrix of a type, with object at the insert's indices from i on, as id.
static bool insert_part(Taker *t, uint32_t type, uint32_t value, const XscInstr *ins, uint32_t i, uint32_t id)
{
	const uint32_t object = xsdk_xsc_operand(ins, 0);
	const uint32_t count = xsdk_xsc_operand_count(ins);
	const uint32_t index = xsdk_xsc_operand(ins, i);
	uint32_t columns[MAX_COLUMNS], held;
	if (!is_matrix(t->s.m, type))
		return i + 1 == count
			? put_words(&t->s, SPV_COMPOSITE_INSERT, type, id, (const uint32_t[]){ object, value, index }, 3)
			: xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "%%%u indexes past its type", (unsigned)ins->result_id);
	uint32_t column = type;
	if (!take_columns(t, type, value, columns, &held) || !step_value(t, &column, index, NULL))
		return false;
	const uint32_t before = columns[index];
	columns[index] = i + 1 == count ? object : t->s.next_id++;
	return (i + 1 == count || insert_part(t, column, before, ins, i + 1, columns[index])) &&
		put_matrix(t, type, id, columns, held);
}

static bool take_insert(Taker *t, const XscInstr *ins)
{
	const uint32_t object = xsdk_xsc_operand(ins, 0);
	const uint32_t count = xsdk_xsc_operand_count(ins);
	uint32_t type = ins->result_type;
	uint32_t held, i = 2, at = 0;
	if (is_matrix(t->s.m, type))
		return insert_part(t, type, xsdk_xsc_operand(ins, 1), ins, i, ins->result_id);
	if (!is_whole(t->s.m, type))
		return put(&t->s, *ins);
	uint32_t *const ids = values_of(t, type, xsdk_xsc_operand(ins, 1), &held);
	if (!ids)
		return false;
	for (; i < count && is_whole(t->s.m, type); i++) {
		if (!step_value(t, &type, xsdk_xsc_operand(ins, i), &at))
			return false;
	}
	uint32_t *out = ids + at;
	if (i == count)
		return type_of(t, object) == type && take_value(t, type, object, &out) &&
			hold(t, ins->result_id, ins->result_type, ids, held);
	const uint32_t id = t->s.next_id++;
	if (!insert_part(t, type, ids[at], ins, i, id) || (!is_matrix(t->s.m, type) && !hold(t, id, type, NULL, 0)))
		return false;
	ids[at] = id;
	return hold(t, ins->result_id, ins->result_type, ids, held);
}

static bool take_construct(Taker *t, const XscInstr *ins)
{
	const uint32_t type = ins->result_type;
	uint32_t count, held;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	const XscInstr *const shape = aggregate(t->s.m, type);
	if (!shape)
		return put(&t->s, *ins);
	if (count != member_count(t->s.m, shape))
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "%%%u: not a value for each member", (unsigned)ins->result_id);
	if (is_matrix(t->s.m, type))
		return column_count(t, type) && put(&t->s, *ins) && hold(t, ins->result_id, type, ops, count);
	uint32_t *const ids = values_of(t, type, 0, &held);
	uint32_t *out = ids;
	for (uint32_t i = 0; ids && i < count; i++) {
		if (type_of(t, ops[i]) != member_type(shape, i))
			return xsdk_xsc_fail(
				t->s.x, XSDK_XSC_MALFORMED, "%%%u: member %u of another type", (unsigned)ins->result_id, (unsigned)i);
		if (!take_value(t, member_type(shape, i), ops[i], &out))
			return false;
	}
	return ids && hold(t, ins->result_id, type, ids, held);
}

// The vectors and scalars of a value, a matrix's its columns, or, with no value, their types.
static bool take_vectors(Taker *t, uint32_t type, const uint32_t **values, uint32_t **out)
{
	const XscInstr *const shape = aggregate(t->s.m, type);
	uint32_t columns[MAX_COLUMNS], count;
	if (!shape) {
		*(*out)++ = values ? *(*values)++ : type;
		return true;
	}
	if (values && is_matrix(t->s.m, type)) {
		if (!take_columns(t, type, *(*values)++, columns, &count))
			return false;
		memcpy(*out, columns, count * sizeof *columns);
		*out += count;
		return true;
	}
	for (uint32_t i = 0; i < member_count(t->s.m, shape); i++) {
		if (!take_vectors(t, member_type(shape, i), values, out))
			return false;
	}
	return true;
}

// The values a type's vectors make, its matrices built after this block's Phis; id is a matrix's own.
static bool build_values(Taker *t, uint32_t type, const uint32_t **vectors, uint32_t id, uint32_t **out)
{
	const XscInstr *const shape = aggregate(t->s.m, type);
	if (!shape) {
		*(*out)++ = *(*vectors)++;
		return true;
	}
	if (is_matrix(t->s.m, type)) {
		const uint32_t count = column_count(t, type);
		id = id ? id : t->s.next_id++;
		Splitter list = t->s;
		list.out = t->after;
		list.count = t->after_count;
		list.capacity = t->after_capacity;
		const bool ok = count && put_words(&list, SPV_COMPOSITE_CONSTRUCT, type, id, *vectors, count) &&
			hold(t, id, type, *vectors, count);
		t->after = list.out;
		t->after_count = list.count;
		t->after_capacity = list.capacity;
		*vectors += count;
		*(*out)++ = id;
		return ok;
	}
	for (uint32_t i = 0; i < member_count(t->s.m, shape); i++) {
		if (!build_values(t, member_type(shape, i), vectors, 0, out))
			return false;
	}
	return true;
}

static bool put_after(Taker *t)
{
	for (size_t i = 0; i < t->after_count; i++) {
		if (!put(&t->s, t->after[i]))
			return false;
	}
	t->after_count = 0;
	return true;
}

// The vectors of a value of a type, in memory of its own.
static uint32_t *vectors_of(Taker *t, uint32_t type, uint32_t id)
{
	uint32_t count;
	const uint32_t *values = values_of(t, type, id, &count);
	uint32_t *const vectors = values ? xsdk_xsc_alloc(t->s.x, part_count(t->s.m, type) * sizeof *vectors) : NULL;
	uint32_t *out = vectors;
	return vectors && take_vectors(t, type, &values, &out) ? vectors : NULL;
}

// A Phi or a select of an array, a struct or a matrix: one of each vector.
static bool take_choice(Taker *t, const XscInstr *ins)
{
	const uint32_t type = ins->result_type;
	uint32_t count, held;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	uint32_t *const ids = values_of(t, type, 0, &held);
	const uint32_t parts = ids ? part_count(t->s.m, type) : 0;
	uint32_t *const types = ids ? xsdk_xsc_alloc(t->s.x, 2 * (size_t)parts * sizeof *types) : NULL;
	uint32_t *out = types;
	if (!types || !take_vectors(t, type, NULL, &out))
		return false;
	const bool phi = ins->opcode == SPV_PHI;
	uint32_t *const vectors = types + parts;
	const uint32_t *const a = phi ? NULL : vectors_of(t, type, ops[1]);
	const uint32_t *const b = phi || !a ? NULL : vectors_of(t, type, ops[2]);
	if (!phi && !b)
		return false;
	if (phi) {
		if (!xsdk_xsc_room(t->s.x, &t->phis, t->phi_count, &t->phi_capacity, sizeof *t->phis))
			return false;
		t->phis[t->phi_count++] = (TakenPhi){ t->s.count, ins };
	}
	for (uint32_t i = 0; i < parts; i++) {
		vectors[i] = t->s.next_id++;
		const uint32_t select[3] = { ops[0], phi ? 0 : a[i], phi ? 0 : b[i] };
		if (!put_words(&t->s, ins->opcode, types[i], vectors[i], phi ? ops : select, phi ? count : 3) ||
			!hold(t, vectors[i], types[i], NULL, 0))
			return false;
	}
	const uint32_t *from = vectors;
	out = ids;
	const bool whole = is_whole(t->s.m, type);
	return build_values(t, type, &from, whole ? 0 : ins->result_id, &out) &&
		(!whole || hold(t, ins->result_id, type, ids, held)) && (phi || put_after(t));
}

// Each such Phi's operands, now that every value they take is apart.
static bool fill_phis(Taker *t)
{
	for (size_t i = 0; i < t->phi_count; i++) {
		const XscInstr *const phi = t->phis[i].phi;
		const uint32_t parts = part_count(t->s.m, phi->result_type);
		uint32_t count;
		const uint32_t *const ops = xsdk_xsc_operands(phi, &count);
		uint32_t *const filled = xsdk_xsc_alloc(t->s.x, (size_t)parts * count * sizeof *filled);
		if (!filled)
			return false;
		for (uint32_t k = 0; k < count; k++) {
			const uint32_t *const vectors = k % 2 ? NULL : vectors_of(t, phi->result_type, ops[k]);
			if (k % 2 == 0 && !vectors)
				return false;
			for (uint32_t p = 0; p < parts; p++)
				filled[(size_t)p * count + k] = vectors ? vectors[p] : ops[k];
		}
		for (uint32_t p = 0; p < parts; p++) {
			XscInstr *const part = &t->s.out[t->phis[i].at + p];
			Splitter one = { .x = t->s.x };
			if (!put_words(&one, SPV_PHI, part->result_type, part->result_id, filled + (size_t)p * count, count))
				return false;
			*part = one.out[0];
		}
	}
	return true;
}

// ---- the module ----

static bool take_variable(Taker *t, uint32_t storage, uint32_t type, uint32_t *id)
{
	const XscInstr *const shape = aggregate(t->s.m, type);
	uint32_t pointer;
	if (!shape)
		return make(t, SPV_TYPE_POINTER, 0, (const uint32_t[]){ storage, type }, 2, &pointer) &&
			put_words(&t->s, SPV_VARIABLE, pointer, (*id)++, &storage, 1);
	for (uint32_t i = 0; i < member_count(t->s.m, shape); i++) {
		if (!take_variable(t, storage, member_type(shape, i), id))
			return false;
	}
	return true;
}

static uint32_t pointee_of(const XscModule *m, const XscInstr *var)
{
	const XscInstr *const pointer = xsdk_xsc_by_result(m, var->result_type);
	return pointer && pointer->opcode == SPV_TYPE_POINTER ? xsdk_xsc_operand(pointer, 1) : 0;
}

static bool take_local(Taker *t, const XscInstr *var)
{
	XscModule *const m = t->s.m;
	const uint32_t type = pointee_of(m, var);
	const uint32_t storage = xsdk_xsc_operand(var, 0);
	const uint32_t count = part_count(m, type);
	if (count > MAX_LOCAL_PARTS)
		return xsdk_xsc_fail(t->s.x, XSDK_XSC_REFUSED, "%s: a local of more than %d vectors, or none (v1)",
			xsdk_xsc_name(m, var->result_id, ""), MAX_LOCAL_PARTS);
	uint32_t id = t->s.next_id;
	t->s.next_id += count;
	t->s.parts[var->result_id] = (XscPart){ id, type };
	m->splits[m->split_count++] = (XscSplit){ var->result_id, { id, type }, storage, count };
	return take_variable(t, storage, type, &id);
}

// A chain from a chain is one of both's indices.
static bool take_chain(Taker *t, const XscInstr *ins)
{
	const uint32_t base = xsdk_xsc_operand(ins, 0);
	if (t->s.parts[base].var)
		return split_chain(&t->s, ins, t->s.parts[base]);
	if (!is_chain(xsdk_xsc_by_result(t->s.m, base)))
		return put(&t->s, *ins);
	uint32_t count;
	const uint32_t *const path = chain_path(t, ins->result_id, 0, &count);
	return path && put_words(&t->s, SPV_ACCESS_CHAIN, ins->result_type, ins->result_id, path, count);
}

// Any other instruction, which takes no array or struct whole, nor a pointer to one.
static bool take_other(Taker *t, const XscInstr *ins)
{
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	for (uint32_t k = 0; k < count; k++) {
		char name[16];
		if (xsdk_xsc_literal_operand(ins->opcode, k) || ops[k] >= t->s.m->id_limit)
			continue;
		if (t->s.parts[ops[k]].var || (ins->result_id && follows(t, ops[k]) && is_whole(t->s.m, type_of(t, ops[k]))))
			return xsdk_xsc_fail(t->s.x, XSDK_XSC_REFUSED, "%s of an array or a struct (v1)",
				xsdk_xsc_op_name(ins->opcode, name, sizeof name));
	}
	return put(&t->s, *ins);
}

static bool take_instruction(Taker *t, const XscInstr *ins, bool in_function)
{
	const uint32_t type = ins->result_type;
	if (ins->opcode == SPV_VARIABLE && t->taken[ins->result_id])
		return take_local(t, ins);
	if (!in_function || ins->opcode == SPV_VARIABLE)
		return put(&t->s, *ins);
	if (ins->opcode != SPV_PHI && !put_after(t))
		return false;
	switch (ins->opcode) {
	case SPV_ACCESS_CHAIN:
	case SPV_IN_BOUNDS_ACCESS_CHAIN:
		return take_chain(t, ins);
	case SPV_LOAD:
		return take_load(t, ins);
	case SPV_STORE:
		return take_store(t, ins);
	case SPV_COMPOSITE_EXTRACT:
		return take_extract(t, ins);
	case SPV_COMPOSITE_INSERT:
		return take_insert(t, ins);
	case SPV_COMPOSITE_CONSTRUCT:
		return take_construct(t, ins);
	case SPV_PHI:
	case SPV_SELECT:
		return aggregate(t->s.m, type) ? take_choice(t, ins) : put(&t->s, *ins);
	case OP_COPY_OBJECT:
	case OP_COPY_LOGICAL: {
		const uint32_t from = xsdk_xsc_operand(ins, 0);
		if (!is_whole(t->s.m, type)) {
			t->s.stands[ins->result_id] = stand_in(&t->s, from);
			t->s.parts[ins->result_id] = t->s.parts[from];
			return true;
		}
		// OpCopyLogical's two types differ in their decorations alone (SPIR-V 1.4, section 3.32.8).
		uint32_t count, own;
		const uint32_t *const ids = values_of(t, type_of(t, from), from, &count);
		if (!ids || !values_of(t, type, 0, &own))
			return false;
		return count == own ? hold(t, ins->result_id, type, ids, count)
							: xsdk_xsc_fail(t->s.x, XSDK_XSC_MALFORMED, "%%%u: a copy of another type's value",
								  (unsigned)ins->result_id);
	}
	case SPV_UNDEF:
		return is_whole(t->s.m, type) || put(&t->s, *ins);
	default:
		return take_other(t, ins);
	}
}

// How a shader uses its locals: chains into each, at an index that's no constant and past a whole element, stores,
// and the constant one stores.
typedef struct {
	uint32_t chains;
	uint32_t open;
	uint32_t deep;
	uint32_t stores;
	uint32_t constant;
} Use;

static void count_uses(const XscModule *m, Use *uses, bool *branches)
{
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		*branches = *branches || ins->opcode == SPV_BRANCH_CONDITIONAL || ins->opcode == SPV_SWITCH;
		if (!is_chain(ins) && ins->opcode != SPV_STORE)
			continue;
		const uint32_t pointer = is_chain(ins) ? ins->result_id : xsdk_xsc_operand(ins, 0);
		uint32_t count;
		Use *const use = &uses[chain_root(m, pointer, &count)];
		if (is_chain(ins)) {
			use->chains++;
			use->deep += count != 2;
			for (uint32_t k = 1; k < xsdk_xsc_operand_count(ins); k++) {
				const XscInstr *const index = xsdk_xsc_by_result(m, xsdk_xsc_operand(ins, k));
				use->open += !index || index->opcode != SPV_CONSTANT;
			}
			continue;
		}
		const XscInstr *const value = xsdk_xsc_by_result(m, xsdk_xsc_operand(ins, 1));
		use->stores++;
		use->deep += count != 1;
		use->constant = value && value->opcode == SPV_CONSTANT_COMPOSITE ? value->result_id : 0;
	}
}

// Whether an instruction makes or takes apart an array, a struct or, but whole, a matrix, or is a chain from a chain.
static bool takes_apart(const XscModule *m, const XscInstr *ins)
{
	const XscInstr *const from = xsdk_xsc_by_result(m, xsdk_xsc_operand(ins, 0));
	switch (ins->opcode) {
	case SPV_LOAD:
	case SPV_COMPOSITE_CONSTRUCT:
		return is_whole(m, ins->result_type);
	case SPV_COMPOSITE_INSERT:
	case SPV_PHI:
	case SPV_SELECT:
		return aggregate(m, ins->result_type) != NULL;
	case SPV_COMPOSITE_EXTRACT:
		return from &&
			(is_whole(m, from->result_type) || (is_matrix(m, from->result_type) && xsdk_xsc_operand_count(ins) > 2));
	case SPV_ACCESS_CHAIN:
	case SPV_IN_BOUNDS_ACCESS_CHAIN:
		return is_chain(from);
	default:
		return ins->opcode == OP_COPY_OBJECT || ins->opcode == OP_COPY_LOGICAL;
	}
}

// Which locals to take apart: a struct; an array, but a constant one stored once and read whole elements, one at an
// index that's no constant, which the lowering reads from the literal pool; and a matrix a chain reaches into, or
// stored more than once among branches.
static bool choose_locals(Taker *t, size_t *count, bool *needed)
{
	const XscModule *const m = t->s.m;
	Use *const uses = xsdk_xsc_alloc(t->s.x, (size_t)m->id_limit * sizeof *uses);
	bool branches = false, in_function = false;
	if (!uses)
		return false;
	count_uses(m, uses, &branches);
	*needed = false;
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		in_function = in_function || ins->opcode == SPV_FUNCTION;
		*needed = *needed || (in_function && takes_apart(m, ins));
		// One with an initialiser is refused later (xsc_compile.c, refuse_initializers).
		if (!xsdk_xsc_declares_local(m, i, 0, m->instr_count) || xsdk_xsc_operand_count(ins) > 1)
			continue;
		const uint32_t type = pointee_of(m, ins);
		const XscInstr *const shape = aggregate(m, type);
		const Use *const u = &uses[ins->result_id];
		if (!shape)
			continue;
		const bool constant = shape->opcode == SPV_TYPE_ARRAY && !aggregate(m, member_type(shape, 0)) &&
			u->stores == 1 && u->constant && u->open && !u->deep;
		const bool whole = shape->opcode == SPV_TYPE_MATRIX && !u->chains && (u->stores < 2 || !branches);
		t->kept[ins->result_id] = constant ? u->constant : 0;
		t->taken[ins->result_id] = !constant && !whole;
		*count += t->taken[ins->result_id];
	}
	*needed = *needed || *count;
	return true;
}

// The module with what was made before its functions, and each matrix's columns after what makes it.
static bool join(Taker *t)
{
	Splitter all = t->s;
	all.out = NULL;
	all.count = all.capacity = 0;
	bool in_function = false;
	for (size_t i = 0; i < t->s.count; i++) {
		const XscInstr *const ins = &t->s.out[i];
		for (size_t k = 0; !in_function && ins->opcode == SPV_FUNCTION && k < t->minted_count; k++) {
			if (!put(&all, t->minted[k]))
				return false;
		}
		in_function = in_function || ins->opcode == SPV_FUNCTION;
		if (!put(&all, *ins))
			return false;
		const Held held = held_of(t, ins->result_id);
		for (uint32_t c = 0; ins->result_id && held.late && c < held.count; c++) {
			const uint32_t column = member_type(aggregate(t->s.m, held.type), 0);
			if (!put_words(&all, SPV_COMPOSITE_EXTRACT, column, t->ids[held.first + c],
					(const uint32_t[]){ ins->result_id, c }, 2))
				return false;
		}
	}
	t->s.m->instrs = all.out;
	t->s.m->instr_count = all.count;
	t->s.m->bound = t->s.next_id;
	return xsdk_xsc_spirv_index(t->s.x, t->s.m);
}

static bool only_makes(uint32_t opcode)
{
	return opcode == SPV_LOAD || opcode == SPV_ACCESS_CHAIN || opcode == SPV_IN_BOUNDS_ACCESS_CHAIN ||
		opcode == SPV_COMPOSITE_EXTRACT || opcode == SPV_COMPOSITE_CONSTRUCT || opcode == SPV_COMPOSITE_INSERT;
}

// Whether a store is to the whole of a local.
static bool stores_local(const XscModule *m, const XscInstr *ins)
{
	const XscInstr *const var = ins->opcode == SPV_STORE ? xsdk_xsc_by_result(m, xsdk_xsc_operand(ins, 0)) : NULL;
	const uint32_t storage = var && var->opcode == SPV_VARIABLE ? xsdk_xsc_operand(var, 0) : 0;
	return storage == SPV_STORAGE_FUNCTION || storage == SPV_STORAGE_PRIVATE;
}

// Loads, chains and parts of values nobody reads gone, and stores to locals nobody does, last first, so what they
// alone read goes too.
static bool drop_unread(Splitter *s)
{
	XscModule *const m = s->m;
	uint32_t *const reads = xsdk_xsc_alloc(s->x, (size_t)m->id_limit * sizeof *reads);
	bool *const gone = xsdk_xsc_alloc(s->x, m->instr_count + 1);
	if (!reads || !gone)
		return false;
	for (int pass = 0; pass < 2; pass++) {
		const uint32_t change = pass ? -1u : 1u;
		for (size_t i = m->instr_count; i-- > 0 && m->instrs[i].opcode != SPV_FUNCTION;) {
			const XscInstr *const ins = &m->instrs[i];
			uint32_t count;
			const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
			const bool local = stores_local(m, ins);
			const uint32_t made = local ? ops[0] : ins->result_id;
			gone[i] = pass && (local || only_makes(ins->opcode)) && !reads[made];
			for (uint32_t k = local; (!pass || gone[i]) && k < count; k++) {
				if (!xsdk_xsc_literal_operand(ins->opcode, k) && ops[k] < m->id_limit)
					reads[ops[k]] += change;
			}
			// A chain the unroller is to work out may read any of its variables.
			const XscSplit *const split =
				(!pass || gone[i]) && only_makes(ins->opcode) && count ? xsdk_xsc_split_of(m, ops[0]) : NULL;
			for (uint32_t k = 0; split && k < split->count; k++)
				reads[split->whole.var + k] += change;
		}
	}
	size_t kept = 0;
	for (size_t i = 0; i < m->instr_count; i++) {
		if (!gone[i])
			m->instrs[kept++] = m->instrs[i];
	}
	m->instr_count = kept;
	return xsdk_xsc_spirv_index(s->x, m);
}

bool xsdk_xsc_split_locals(Xsc *x, XscModule *m)
{
	const size_t limit = m->id_limit;
	size_t count = 0;
	bool needed;
	Taker t = { .s = { .x = x, .m = m, .next_id = m->id_limit }, .held_limit = limit };
	t.s.parts = xsdk_xsc_alloc(x, limit * sizeof *t.s.parts);
	t.s.stands = xsdk_xsc_alloc(x, limit * sizeof *t.s.stands);
	t.held = xsdk_xsc_alloc(x, limit * sizeof *t.held);
	t.taken = xsdk_xsc_alloc(x, limit);
	t.kept = xsdk_xsc_alloc(x, limit * sizeof *t.kept);
	if (!t.s.parts || !t.s.stands || !t.held || !t.taken || !t.kept || !choose_locals(&t, &count, &needed))
		return false;
	if (!needed)
		return true;
	XscSplit *const splits = xsdk_xsc_alloc(x, (m->split_count + count) * sizeof *splits);
	if (!splits)
		return false;
	if (m->split_count)
		memcpy(splits, m->splits, m->split_count * sizeof *splits);
	m->splits = splits;
	bool in_function = false;
	for (size_t i = 0; i < m->instr_count; i++) {
		in_function = in_function || m->instrs[i].opcode == SPV_FUNCTION;
		if (!take_instruction(&t, &m->instrs[i], in_function))
			return false;
	}
	uint32_t *const stands = t.s.stands;
	if (!fill_phis(&t) || !join(&t))
		return false;
	t.s.stands = xsdk_xsc_alloc(x, (size_t)m->id_limit * sizeof *stands);
	if (!t.s.stands)
		return false;
	memcpy(t.s.stands, stands, limit * sizeof *stands);
	return replace_members(&t.s) && drop_unread(&t.s);
}

// ---- what a shader does past its outputs ----

enum {
	OP_NOP = 0,
	OP_IMAGE_WRITE = 99,
	OP_ATOMIC_LOAD = 227,
	OP_ATOMIC_XOR = 242,
	OP_ATOMIC_F_MIN = 5614,
	OP_ATOMIC_F_MAX = 5615,
	OP_ATOMIC_F_ADD = 6035,
	OP_CONTROL_BARRIER = 224,
	OP_MEMORY_BARRIER = 225,
	OP_UNREACHABLE = 255,
	OP_NO_LINE = 317,
};

// Whether an instruction does nothing past the value it gives, which the lowering refuses where it's read if xost
// doesn't know it, or what it does is what xost reads or may drop.
static bool knows_effect(const XscModule *m, const XscInstr *ins)
{
	switch (ins->opcode) {
	case SPV_STORE: {
		uint32_t count;
		const XscInstr *const var = xsdk_xsc_by_result(m, chain_root(m, xsdk_xsc_operand(ins, 0), &count));
		const uint32_t storage = var && var->opcode == SPV_VARIABLE ? xsdk_xsc_operand(var, 0) : SC_INPUT;
		return storage == SPV_STORAGE_FUNCTION || storage == SPV_STORAGE_PRIVATE || storage == SC_OUTPUT;
	}
	case OP_NOP:
	case SPV_LINE:
	case OP_NO_LINE:
	case SPV_FUNCTION_END:
	case SPV_LABEL:
	case OP_CONTROL_BARRIER:
	case OP_MEMORY_BARRIER:
	case SPV_LOOP_MERGE:
	case SPV_SELECTION_MERGE:
	case SPV_BRANCH:
	case SPV_BRANCH_CONDITIONAL:
	case SPV_SWITCH:
	case SPV_KILL:
	case SPV_RETURN:
	case SPV_RETURN_VALUE:
	case OP_UNREACHABLE:
		return true;
	default: {
		// One that gives a value starts with its type.
		const XscInstr *const type = ins->word_count ? xsdk_xsc_by_result(m, ins->words[0]) : NULL;
		return type && type->opcode >= SPV_TYPE_VOID && type->opcode <= SPV_TYPE_FUNCTION;
	}
	}
}

static bool is_atomic(uint32_t opcode)
{
	return (opcode >= OP_ATOMIC_LOAD && opcode <= OP_ATOMIC_XOR) || opcode == OP_ATOMIC_F_MIN ||
		opcode == OP_ATOMIC_F_MAX || opcode == OP_ATOMIC_F_ADD;
}

bool xsdk_xsc_check_effects(Xsc *x, const XscModule *m)
{
	bool in_function = false;
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		in_function = in_function || ins->opcode == SPV_FUNCTION;
		if (!in_function || (!is_atomic(ins->opcode) && knows_effect(m, ins)))
			continue;
		char name[16];
		const char *const what = ins->opcode == SPV_STORE ? "a store to other than an output or a local"
			: ins->opcode == OP_IMAGE_WRITE               ? "a store to an image"
			: is_atomic(ins->opcode)                      ? "an atomic operation"
														  : xsdk_xsc_op_name(ins->opcode, name, sizeof name);
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s, which xost has no code for (v1)", what);
	}
	return true;
}

// None of RB_BLENDCONTROL's 32 factors is a second colour's (docs/HARDWARE.md, "Flat inputs, and the blend codes
// without a name").
bool xsdk_xsc_check_second_color(Xsc *x, const XscModule *m)
{
	for (size_t i = 0; i < m->decoration_count; i++) {
		const XscDecoration *const d = &m->decorations[i];
		if (d->decoration == SPV_DEC_INDEX && xsdk_xsc_decoration_arg(d, 0))
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED,
				"%s: layout(index = 1) is a second colour to blend by, which the GPU's blender can't read",
				xsdk_xsc_name(m, d->target, "an output"));
	}
	return true;
}
