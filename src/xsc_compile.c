#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xsc_lower.h"

// xost's compiler: SPIR-V in, a container and what it needs out, as xenos-toolchain/xsc/lower.py's lower_ex gives them.

enum {
	// xsdk's split of the registers (xenos-toolchain/xasm/program.py XSDK_REGISTERS).
	XSDK_PIXEL_REGISTERS = 64,
	XSDK_VERTEX_REGISTERS = 64,
	MODEL_VERTEX = 0,
	// A loop constant counts 8 bits of passes (xenia:src/xenia/gpu/xenos.h:1086-1097).
	MAX_LOOP_PASSES = 255,
};

// make works it out (Makefile, XSC_VERSION).
#ifndef XSDK_XSC_SOURCE_HASH
#error "XSDK_XSC_SOURCE_HASH names the compiler's version"
#endif

const char *xsdk_xsc_version(void)
{
	return XSDK_XSC_SOURCE_HASH;
}

void xsdk_xsc_default_options(XsdkXscOptions *options)
{
	*options = (XsdkXscOptions){ .pixel_registers = XSDK_PIXEL_REGISTERS,
		.vertex_registers = XSDK_VERTEX_REGISTERS,
		.optimize = false,
		.group_fetches = true,
		.instanced = false };
}

static bool has_opcode(const XscModule *m, uint32_t opcode)
{
	for (size_t i = 0; i < m->instr_count; i++) {
		if (m->instrs[i].opcode == opcode)
			return true;
	}
	return false;
}

// Refused both ways: the first way's reason, then the second's.
static bool refused_both(Xsc *x, const char *first)
{
	char second[XSDK_XSC_MESSAGE_BYTES];
	memcpy(second, x->message, sizeof second);
	(void)snprintf(x->message, sizeof x->message, "%.250s; %.250s", first, second);
	return false;
}

// A Function or Private variable takes what's stored to it alone, so an initializer (SPIR-V 1.0, section 3.32.8,
// OpVariable), which xost would drop, is refused.
static bool refuse_initializers(Xsc *x, const XscModule *m)
{
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		const uint32_t storage = xsdk_xsc_operand(ins, 0);
		if (ins->opcode == SPV_VARIABLE && xsdk_xsc_operand_count(ins) > 1 &&
			(storage == SPV_STORAGE_FUNCTION || storage == SPV_STORAGE_PRIVATE))
			return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "%s (%%%u), a Function or Private variable with an initializer",
				xsdk_xsc_name(m, ins->result_id, ""), (unsigned)ins->result_id);
	}
	return true;
}

// A pixel shader. An if/else or discard the fragment lowering refuses where the unroller didn't run, one that changes a
// value in one arm alone among them, as spirv-opt leaves HLSL's in a Phi, or a discard beside another if/else, goes
// through the unroller, which merges what the arms leave apart by selects and defers each discard to one kill-if at
// the end, then the fragment lowering again; what compiled before compiles as it did. Refused both ways, it gives
// both reasons.
static bool lower_pixel(
	Xsc *x, XscModule *m, const XsdkXscOptions *options, bool unrolled, XscInterface *si, XscLowered *out)
{
	if (xsdk_xsc_lower_fragment(x, m, options, si, out))
		return true;
	if (x->status != XSDK_XSC_REFUSED || unrolled ||
		(!has_opcode(m, SPV_BRANCH_CONDITIONAL) && !has_opcode(m, SPV_KILL)))
		return false;
	char fragment[XSDK_XSC_MESSAGE_BYTES];
	memcpy(fragment, x->message, sizeof fragment);
	x->status = XSDK_XSC_OK;
	x->message[0] = '\0';
	// The interface is resolved again; nothing the refused lowering wrote is kept.
	*out = (XscLowered){ .instance = XSC_NONE };
	bool refused, ran;
	if (xsdk_xsc_unroll(x, m, true, &refused, &ran) && xsdk_xsc_lower_fragment(x, m, options, si, out))
		return true;
	return x->status == XSDK_XSC_REFUSED ? refused_both(x, fragment) : false;
}

// Loops unrolled, or kept for hardware loops where a block counts them; a pixel shader's loop that won't unroll as the
// one shape of hardware loop a bare uniform counts (xsc_lower_loop.c). Refused both ways, it gives both reasons.
static bool lower(Xsc *x, XscModule *m, const XsdkXscOptions *options, XscInterface *si, XscLowered *out)
{
	if (!m->entry_point_count)
		return xsdk_xsc_fail(x, XSDK_XSC_MALFORMED, "list index out of range");
	if (!refuse_initializers(x, m))
		return false;
	const bool pixel = m->entry_points[0].model != MODEL_VERTEX;
	bool refused, ran;
	if (!xsdk_xsc_unroll(x, m, false, &refused, &ran)) {
		if (!refused || !pixel || !has_opcode(m, SPV_LOOP_MERGE))
			return false;
		char unrolling[XSDK_XSC_MESSAGE_BYTES];
		memcpy(unrolling, x->message, sizeof unrolling);
		x->status = XSDK_XSC_OK;
		x->message[0] = '\0';
		if (xsdk_xsc_lower_real_loop(x, m, options->pixel_registers, si, out) || x->status != XSDK_XSC_REFUSED)
			return x->status == XSDK_XSC_OK;
		return refused_both(x, unrolling);
	}
	if (pixel)
		return lower_pixel(x, m, options, ran, si, out);
	return xsdk_xsc_lower_vertex(x, m, options, si, out);
}

static uint32_t or_zero(int64_t value)
{
	return value == XSC_NONE ? 0 : (uint32_t)value;
}

// Where each block's registers, each sampler's fetch constant and each comparison's register landed: blocks first, then
// samplers, then comparisons, then the instance group, then the vertex base.
static XsdkXscResource *resources(const XscInterface *si, int64_t instance, size_t *count)
{
	const int64_t vertex_base = si->pixel ? XSC_NONE : xsdk_xsc_index_reg(si, XSC_ROLE_VERTEX_INDEX);
	*count =
		si->block_count + si->sampler_count + si->comparison_count + (instance != XSC_NONE) + (vertex_base != XSC_NONE);
	XsdkXscResource *const out = calloc(*count ? *count : 1, sizeof *out);
	if (!out)
		return NULL;
	for (size_t i = 0; i < si->block_count; i++) {
		const XscBlock *const b = &si->blocks[i];
		out[i] = (XsdkXscResource){ b->push ? XSDK_XSC_PUSH_CONSTANTS : XSDK_XSC_UNIFORM_BUFFER,
			or_zero(b->var->descriptor_set), or_zero(b->var->binding), b->reg, b->regs };
	}
	for (size_t i = 0; i < si->sampler_count; i++) {
		const XscVarUse *const s = &si->samplers[i];
		out[si->block_count + i] =
			(XsdkXscResource){ XSDK_XSC_SAMPLER, or_zero(s->var->descriptor_set), or_zero(s->var->binding), s->a, 1 };
	}
	for (size_t i = 0; i < si->comparison_count; i++) {
		const XscVarUse *const c = &si->comparisons[i];
		out[si->block_count + si->sampler_count + i] = (XsdkXscResource){ XSDK_XSC_COMPARISON,
			or_zero(c->var->descriptor_set), or_zero(c->var->binding), c->a, 1 };
	}
	if (instance != XSC_NONE)
		out[*count - 1 - (vertex_base != XSC_NONE)] =
			(XsdkXscResource){ XSDK_XSC_INSTANCE, 0, 0, (uint32_t)instance, 1 };
	if (vertex_base != XSC_NONE)
		out[*count - 1] = (XsdkXscResource){ XSDK_XSC_VERTEX_BASE, 0, 0, (uint32_t)vertex_base, 1 };
	return out;
}

// The needs and their names in one allocation, as the arena they're in goes.
static XsdkXscNeed *copy_needs(const XscLowered *lowered)
{
	size_t name_bytes = 0;
	for (size_t i = 0; i < lowered->need_count; i++)
		name_bytes += lowered->needs[i].name ? strlen(lowered->needs[i].name) + 1 : 0;
	const size_t need_bytes = lowered->need_count * sizeof *lowered->needs;
	XsdkXscNeed *const needs = malloc(need_bytes + name_bytes + 1);
	if (!needs)
		return NULL;
	if (need_bytes)
		memcpy(needs, lowered->needs, need_bytes);
	char *names = (char *)needs + need_bytes;
	for (size_t i = 0; i < lowered->need_count; i++) {
		if (!needs[i].name)
			continue;
		const size_t length = strlen(needs[i].name) + 1;
		memcpy(names, needs[i].name, length);
		needs[i].name = names;
		names += length;
	}
	return needs;
}

static bool copy_out(Xsc *x, const XscInterface *si, const XscLowered *lowered, XsdkXscShader *shader)
{
	shader->container = malloc(lowered->container_bytes ? lowered->container_bytes : 1);
	shader->needs = copy_needs(lowered);
	shader->resources = resources(si, lowered->instance, &shader->resource_count);
	if (!shader->container || !shader->needs || !shader->resources)
		return xsdk_xsc_fail(x, XSDK_XSC_OUT_OF_MEMORY, "out of memory");
	memcpy(shader->container, lowered->container, lowered->container_bytes);
	shader->container_bytes = lowered->container_bytes;
	shader->need_count = lowered->need_count;
	return true;
}

static XsdkXscStatus compile_once(
	const uint32_t *spirv, size_t spirv_words, const XsdkXscOptions *options, XsdkXscShader *shader)
{
	memset(shader, 0, sizeof *shader);
	Xsc x = { .status = XSDK_XSC_OK };
	XscModule m;
	XscInterface si;
	XscLowered lowered = { .instance = XSC_NONE };
	const bool ok = xsdk_xsc_spirv_parse(&x, spirv, spirv_words, &m) && xsdk_xsc_spirv_zero_nulls(&x, &m) &&
		xsdk_xsc_spirv_discards(&x, &m) && xsdk_xsc_inline(&x, &m) && xsdk_xsc_check_builtins(&x, &m) &&
		xsdk_xsc_check_effects(&x, &m) && xsdk_xsc_check_second_color(&x, &m) && xsdk_xsc_split_varyings(&x, &m) &&
		xsdk_xsc_split_locals(&x, &m) && xsdk_xsc_switches(&x, &m) && xsdk_xsc_ssa_loops(&x, &m) &&
		lower(&x, &m, options, &si, &lowered) && copy_out(&x, &si, &lowered, shader);
	if (!ok && x.status == XSDK_XSC_OK)
		xsdk_xsc_fail(&x, XSDK_XSC_MALFORMED, "failed without an error");
	if (x.status != XSDK_XSC_OK)
		xsdk_xsc_free(shader);
	memcpy(shader->message, x.message, sizeof shader->message);
	xsdk_xsc_release(&x);
	return x.status;
}

// A pixel shader whose fetches, laid out together, keep more registers live than the split gives it is laid out as
// before milestone 36 instead, each fetch where its work is: slower to fetch, but drawn (vulkan4xenon milestone 18).
XsdkXscStatus xsdk_xsc_compile(
	const uint32_t *spirv, size_t spirv_words, const XsdkXscOptions *options, XsdkXscShader *shader)
{
	const XsdkXscStatus status = compile_once(spirv, spirv_words, options, shader);
	if (status != XSDK_XSC_REGISTERS || !options->group_fetches)
		return status;
	XsdkXscOptions apart = *options;
	apart.group_fetches = false;
	return compile_once(spirv, spirv_words, &apart, shader);
}

void xsdk_xsc_free(XsdkXscShader *shader)
{
	free(shader->container);
	free(shader->needs);
	free(shader->resources);
	shader->container = NULL;
	shader->needs = NULL;
	shader->resources = NULL;
	shader->container_bytes = shader->need_count = shader->resource_count = 0;
}

uint32_t xsdk_xsc_loop_passes(int32_t start, int32_t step, int32_t n)
{
	assert(step > 0);
	if (n <= start)
		return 0;
	const int64_t passes = ((int64_t)n - start + step - 1) / step;
	return passes > MAX_LOOP_PASSES ? MAX_LOOP_PASSES : (uint32_t)passes;
}
