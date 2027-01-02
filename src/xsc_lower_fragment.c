#include "xsc_lower.h"

// A pixel shader, lowered as lower.py's lower_fragment lowers it: samples and derivatives first, then one value, or an
// if/else of them as cnd selects, or a discard, to the color.

enum {
	// getGradients' .xzxz is ddx(src.xy) and .ywyw ddy(src.xy).
	GRADIENT_X = 0xE4,
	GRADIENT_Y = 0x39,
	// A pixel shader's depth goes to export 61, its x alone (xenia:src/xenia/gpu/ucode.h:1842,
	// dxbc_shader_translator.cc:1591-1594).
	EXPORT_DEPTH = 61,
	WRITE_X = 0x1,
	// SPIR-V's comparisons, OpIEqual to OpFUnordGreaterThanEqual (SPIR-V 1.0, section 3.32.13).
	FIRST_COMPARISON = 170,
	LAST_COMPARISON = 191,
	// Outputs at locations 0 to 3 go to exports 0 to 3, oC0 to oC3 (xenia:src/xenia/gpu/ucode.h:1836-1839).
	COLOR_OUTPUTS = 4,
	// D3D9's VFACE on a face the pipeline takes for its front, positive as D3D9's; unverified till xsdk_test's "hlsl:
	// VFACE" check runs on the console.
	VFACE_FRONT = 1,
};

typedef struct Region Region;

// A value one if/else arm stores, or an if/else of two regions: the select's comparison, NULL for a value.
struct Region {
	const XscInstr *cmp;
	uint32_t value;
	const Region *on_true;
	const Region *on_false;
};

typedef struct {
	XscLower l;
	const XscStores *stores;
	const bool *locals;
	bool *gathered;
	// The colour outputs by location, the value each is given and the export it goes to.
	uint32_t out_vars[COLOR_OUTPUTS];
	uint32_t out_values[COLOR_OUTPUTS];
	int64_t out_exports[COLOR_OUTPUTS];
	size_t out_count;
	// What gl_FragDepth is given; 0 for none.
	uint32_t depth_value;
	// The local the if/else assigns, read after it merges; 0 for none.
	uint32_t merged_local;
	const Region *region;
	uint32_t region_target;
	const XscInstr *kill_cmp;
	bool kill_on_true;
	int64_t *slots;
	size_t slot_count;
	size_t slot_capacity;
} Fragment;

static bool is_local(const Fragment *f, uint32_t id)
{
	return id < f->l.m->id_limit && f->locals[id];
}

static int64_t origin_swizzle(XscOrigin o)
{
	return o.comp == XSC_BROADCAST ? 0 : xsdk_xsc_bsw(o.comp);
}

// Whether any use reads gl_FragCoord's z or w: through any use but one component's, all four (lower.py
// _frag_coord_reads).
static bool reads_depth(Xsc *x, const XscModule *m, const XscType *types, const XscVar *coord, bool *depth)
{
	*depth = false;
	// A float2 FragCoord, as HLSL may declare SV_Position, has no z or w.
	const XscType *const t = xsdk_xsc_type(m, types, (uint64_t)coord->pointee);
	if (t && t->kind == XSC_TYPE_VECTOR && t->count <= 2)
		return true;
	const uint32_t var = coord->vid;
	bool *const loads = xsdk_xsc_alloc(x, m->id_limit);
	if (!loads)
		return false;
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		if (ins->opcode == SPV_LOAD && xsdk_xsc_operand(ins, 0) == var && ins->result_id < m->id_limit) {
			loads[ins->result_id] = true;
		} else if (ins->opcode == SPV_ACCESS_CHAIN && xsdk_xsc_operand(ins, 0) == var) {
			const XscInstr *const c = xsdk_xsc_by_result(m, xsdk_xsc_operand(ins, 1));
			const uint32_t comp = c && c->opcode == SPV_CONSTANT ? xsdk_xsc_operand(c, 0) : 2;
			*depth = *depth || comp == 2 || comp == 3;
		}
	}
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		uint32_t count;
		const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
		const bool load0 = count > 0 && ops[0] < m->id_limit && loads[ops[0]];
		if (ins->opcode == SPV_COMPOSITE_EXTRACT) {
			*depth = *depth || (load0 && count > 1 && (ops[1] == 2 || ops[1] == 3));
			continue;
		}
		if (ins->opcode == SPV_VECTOR_SHUFFLE) {
			const XscInstr *const first = xsdk_xsc_by_result(m, xsdk_xsc_operand(ins, 0));
			if (!first)
				return xsdk_xsc_fail(x, XSDK_XSC_MALFORMED, "%%%u: no instruction xost reads makes it",
					(unsigned)xsdk_xsc_operand(ins, 0));
			const XscType *const t = xsdk_xsc_type(m, types, first->result_type);
			const uint32_t size = t && t->kind == XSC_TYPE_VECTOR ? t->count : 1;
			const bool load1 = count > 1 && ops[1] < m->id_limit && loads[ops[1]];
			for (uint32_t k = 2; k < count; k++) {
				const uint32_t c = ops[k];
				*depth = *depth || (load0 && (c == 2 || c == 3)) || (load1 && (c == size + 2 || c == size + 3));
			}
			continue;
		}
		for (uint32_t k = ins->opcode == SPV_EXT_INST ? 2 : 0; k < count; k++)
			*depth = *depth || (ops[k] < m->id_limit && loads[ops[k]]);
	}
	return true;
}

// Vulkan's gl_FragCoord is the pixel's centre: the column and row, |xy| as the sign bits are flags, plus the constant
// xsdk keeps at 0.5 and 0.5 more than the band's top row, as under a tiled pass's window offset the row is the band's
// (xsdk:docs/HARDWARE.md, "Tiling's registers and packets, milestone 44 step 1").
static bool frag_coord_register(XscLower *l, const XscInterface *si, int64_t param_reg)
{
	const int64_t coord = xsdk_xsc_fresh(l);
	const XscSrc params = xsc_temp(param_reg | XSC_ABS_SOURCE);
	if (!xsc_emit2(l, XSC_VECTOR_ADD, params, xsc_plain(xsc_const(XSDK_XSC_FRAG_COORD_CONSTANT)), coord, false, 0x3))
		return false;
	l->inputs[si->frag_coord->vid] = coord;
	return true;
}

// D3D9's VPOS is the pixel's column and row, whole as its centres sit on whole coordinates under PIX_CENTER_D3D
// (xsdk:docs/HARDWARE.md, "Triangle fans, and raster facts through vulkan4xenon"): gl_FragCoord less 0.5, the
// parameters' |xy| plus c255's zw, which xsdk keeps at 0 and the band's top row. Its z and w, past D3D9's two, read 0.
static bool vpos_register(XscLower *l, const XscInterface *si, int64_t param_reg)
{
	const int64_t vpos = xsdk_xsc_fresh(l);
	const int64_t zw[2] = { 2, 3 };
	const XscSrc top = xsc_src(xsc_const(XSDK_XSC_FRAG_COORD_CONSTANT), false, xsdk_xsc_swz(zw, 2));
	if (!xsc_emit2(l, XSC_VECTOR_ADD, xsc_temp(param_reg | XSC_ABS_SOURCE), top, vpos, false, 0x3))
		return false;
	const XscType *const t = xsdk_xsc_type(l->m, l->types, (uint64_t)si->vpos->pointee);
	if (t && t->kind == XSC_TYPE_VECTOR && t->count > 2 &&
		xsdk_xsc_emit_copy(
			l, xsc_const(XSDK_XSC_FRAG_COORD_CONSTANT), vpos, false, false, xsdk_xsc_bsw(2), 0xC, false) == XSC_NONE)
		return false;
	l->inputs[si->vpos->vid] = vpos;
	return true;
}

// gl_FrontFacing, 1.0 on a front face and 0.0 on a back one: the pixel parameters' x is negative on a back face, and
// rcpc keeps the sign of column 0's zero for the compare (xenia:src/xenia/gpu/registers.h:224-227).
static bool front_facing_register(XscLower *l, const XscInterface *si, int64_t param_reg)
{
	const int64_t sign = xsdk_xsc_emit_scalar(l, XSC_SCALAR_RCPC, xsdk_xsc_fresh(l), xsc_reg(param_reg), 0, WRITE_X);
	if (sign == XSC_NONE)
		return false;
	const int64_t face = xsdk_xsc_fresh(l);
	const XscSrc x = xsc_src(xsc_reg(sign), false, xsdk_xsc_bsw(0));
	if (!xsc_emit2(l, XSC_VECTOR_SGE, x, xsc_src(xsc_reg(sign), true, xsdk_xsc_bsw(0)), face, false, 0xF))
		return false;
	l->inputs[si->front_facing->vid] = face;
	return true;
}

// D3D9's VFACE, VFACE_FRONT on a front face and its negative on a back one, by the sign gl_FrontFacing reads: rcpc
// keeps the parameters' x's, column 0's -0.0 as -FLT_MAX, for cndge (xenia:src/xenia/gpu/registers.h:224-227).
static bool vface_register(XscLower *l, const XscInterface *si, int64_t param_reg)
{
	const int64_t sign = xsdk_xsc_emit_scalar(l, XSC_SCALAR_RCPC, xsdk_xsc_fresh(l), xsc_reg(param_reg), 0, WRITE_X);
	const int64_t front = xsdk_xsc_literal_splat(l, VFACE_FRONT);
	if (sign == XSC_NONE || front == XSC_NONE)
		return false;
	const int64_t face = xsdk_xsc_fresh(l);
	if (!xsc_emit3(l, XSC_VECTOR_CND_GE, xsc_src(xsc_reg(sign), false, xsdk_xsc_bsw(0)), xsc_plain(xsc_const(front)),
			xsc_negated(xsc_const(front)), face, false, 0xF))
		return false;
	l->inputs[si->vface->vid] = face;
	return true;
}

// Vulkan's gl_PointCoord is the parameters' |zw|, 0 to 1 across a point sprite from its top left, as Xenia fills them
// for a point list (xenia:src/xenia/gpu/dxbc_shader_translator.cc:735-748, d3d12/pipeline_cache.cc:923-928).
static bool point_coord_register(XscLower *l, const XscInterface *si, int64_t param_reg)
{
	const int64_t coord = xsdk_xsc_fresh(l);
	const int64_t zw[2] = { 2, 3 };
	const XscSrc params = xsc_src(xsc_reg(param_reg | XSC_ABS_SOURCE), false, xsdk_xsc_swz(zw, 2));
	if (!xsc_emit2(l, XSC_VECTOR_MAX, params, params, coord, false, 0x3))
		return false;
	l->inputs[si->point_coord->vid] = coord;
	return true;
}

static bool gather(Fragment *f, uint32_t ssa);

// The derivative of src's components first and first + 1 into r's lanes in mask: getGradients takes two components
// a fetch, so a vec3's or vec4's z and w take a second.
static bool derivative_pair(XscLower *l, const XscInstr *ins, int64_t src, int64_t first, int64_t r, int64_t mask)
{
	const int64_t grad = xsdk_xsc_fresh(l);
	XscFetch t = xsdk_xsc_template_tfetch();
	t.opcode = XSC_FETCH_GET_GRADIENTS;
	t.src_swizzle = first | (first + 1) << 2;
	t.dest = grad;
	t.src = src;
	if (!xsdk_xsc_program_tfetch(l->x, l->p, &t))
		return false;
	if (ins->opcode == SPV_DPDX || ins->opcode == SPV_DPDY) {
		const XscSrc s = xsc_src(xsc_reg(grad), false, ins->opcode == SPV_DPDX ? GRADIENT_X : GRADIENT_Y);
		return xsc_emit2(l, XSC_VECTOR_MAX, s, s, r, false, mask);
	}
	// fwidth = |ddx| + |ddy|.
	const int64_t ag = xsdk_xsc_fresh(l);
	if (!xsc_emit2(l, XSC_VECTOR_MAX, xsc_temp(grad), xsc_negated(xsc_reg(grad)), ag, false, 0xF))
		return false;
	const XscSrc x = xsc_src(xsc_reg(ag), false, GRADIENT_X);
	return xsc_emit2(l, XSC_VECTOR_ADD, x, xsc_src(xsc_reg(ag), false, GRADIENT_Y), r, false, mask);
}

bool xsdk_xsc_emit_derivative(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	const XscOperand src = xsdk_xsc_to_reg(l, xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 0)));
	if (xsc_failed(l))
		return false;
	const bool wide = xsdk_xsc_vec_size(l, xsdk_xsc_operand(ins, 0)) > 2;
	const int64_t r = xsdk_xsc_fresh(l);
	if (!derivative_pair(l, ins, src.value, 0, r, wide ? 0x3 : 0xF) ||
		(wide && !derivative_pair(l, ins, src.value, 2, r, 0xC)))
		return false;
	l->deriv_reg[ssa] = r;
	return true;
}

// One of what a hardware loop's pass works out is lowered in the pass (xsc_in_pass).
static bool gather_derivative(Fragment *f, uint32_t ssa, const XscInstr *ins)
{
	XscLower *const l = &f->l;
	return gather(f, xsdk_xsc_operand(ins, 0)) &&
		(l->deriv_reg[ssa] != XSC_NONE || xsc_in_pass(l, ssa) || xsdk_xsc_emit_derivative(l, ssa, ins));
}

static bool use_slot(Fragment *f, int64_t slot)
{
	for (size_t i = 0; i < f->slot_count; i++) {
		if (f->slots[i] == slot)
			return true;
	}
	if (!xsdk_xsc_room(f->l.x, &f->slots, f->slot_count, &f->slot_capacity, sizeof *f->slots))
		return false;
	f->slots[f->slot_count++] = slot;
	return true;
}

// A tfetch, its coordinate's work and any sample that coordinate or its LOD reads first; one at what a hardware loop's
// pass works out is lowered in the pass (xsc_in_pass), its sampler declared now.
static bool gather_sample(Fragment *f, uint32_t ssa, const XscInstr *ins)
{
	uint32_t inputs[XSC_SAMPLE_INPUTS];
	const uint32_t count = xsdk_xsc_sample_inputs(ins, inputs);
	for (uint32_t i = 0; i < count; i++) {
		if (!gather(f, inputs[i]))
			return false;
	}
	int64_t slot;
	const bool ok = xsc_in_pass(&f->l, ssa) ? xsdk_xsc_sample_slot(&f->l, ins, &slot)
											: xsdk_xsc_emit_sample(&f->l, ssa, ins, &slot);
	return ok && use_slot(f, slot);
}

// A hardware loop's samples: those its values on entry read, and those its passes read.
static bool gather_loop(Fragment *f, const XscHardwareLoop *loop)
{
	const XscModule *const m = f->l.m;
	bool ok = !loop->break_condition || gather(f, loop->break_condition);
	for (size_t c = loop->carried_first; ok && c < loop->carried_first + loop->carried_count; c++)
		ok = gather(f, m->carried[c].init) && gather(f, m->carried[c].next);
	return ok;
}

static bool gather_value(Fragment *f, uint32_t ssa)
{
	const XscModule *const m = f->l.m;
	const XscInstr *const ins = xsdk_xsc_by_result(m, ssa);
	if (!ins)
		return true;
	const uint32_t op = ins->opcode;
	if (op == XSC_OP_LOOP_RESULT && f->l.loop_of[ssa] >= 0)
		return gather_loop(f, &m->loops[f->l.loop_of[ssa]]);
	if (op == SPV_DPDX || op == SPV_DPDY || op == SPV_FWIDTH)
		return gather_derivative(f, ssa, ins);
	if (op == SPV_IMAGE_SAMPLE_IMPLICIT_LOD || op == SPV_IMAGE_SAMPLE_EXPLICIT_LOD ||
		op == SPV_IMAGE_SAMPLE_DREF_IMPLICIT_LOD || op == SPV_IMAGE_SAMPLE_DREF_EXPLICIT_LOD ||
		op == SPV_IMAGE_SAMPLE_PROJ_IMPLICIT_LOD || op == SPV_IMAGE_SAMPLE_PROJ_EXPLICIT_LOD)
		return gather_sample(f, ssa, ins);
	const uint32_t base = xsdk_xsc_operand(ins, 0);
	const uint32_t stored = base < m->id_limit ? f->l.local_store[base] : 0;
	if ((op == SPV_LOAD || op == SPV_ACCESS_CHAIN) && f->merged_local && base == f->merged_local)
		return true;
	if (op == SPV_LOAD && stored)
		return gather(f, stored);
	if (op == SPV_ACCESS_CHAIN)
		return !stored || gather(f, stored);
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	for (uint32_t i = op == SPV_EXT_INST ? 2 : 0; i < count; i++) {
		if (xsdk_xsc_by_result(m, ops[i]) && !gather(f, ops[i]))
			return false;
	}
	return true;
}

// Every sample and derivative a value reads, emitted before the colors' alloc as fetches go there.
static bool gather(Fragment *f, uint32_t ssa)
{
	if (ssa < f->l.m->id_limit) {
		if (f->gathered[ssa])
			return true;
		f->gathered[ssa] = true;
	}
	if (!xsdk_xsc_enter(&f->l))
		return false;
	const bool ok = gather_value(f, ssa);
	f->l.depth--;
	return ok;
}

// The instructions after a label, through its block's terminator.
static void block_span(const XscModule *m, uint32_t label, size_t *start, size_t *end)
{
	const XscInstr *const ins = xsdk_xsc_by_result(m, label);
	*start = *end = 0;
	if (!ins || ins->opcode != SPV_LABEL)
		return;
	size_t i = (size_t)(ins - m->instrs) + 1;
	*start = i;
	while (i < m->instr_count) {
		const uint32_t op = m->instrs[i++].opcode;
		if (op == SPV_BRANCH || op == SPV_BRANCH_CONDITIONAL || op == SPV_KILL || op == SPV_RETURN ||
			op == SPV_RETURN_VALUE)
			break;
	}
	*end = i;
}

static bool has_kill(const XscModule *m, uint32_t label)
{
	size_t start, end;
	block_span(m, label, &start, &end);
	for (size_t i = start; i < end; i++) {
		if (m->instrs[i].opcode == SPV_KILL)
			return true;
	}
	return false;
}

// The variable an instruction stores whole or, through an access chain, in part; 0 for one that isn't a store.
static uint32_t stored_variable(const XscModule *m, const XscInstr *ins, bool *part)
{
	const uint32_t target = ins->opcode == SPV_STORE ? xsdk_xsc_operand(ins, 0) : 0;
	const XscInstr *const chain = target ? xsdk_xsc_by_result(m, target) : NULL;
	*part = chain && chain->opcode == SPV_ACCESS_CHAIN;
	return *part ? xsdk_xsc_operand(chain, 0) : target;
}

// Refuses var stored, whole or in part, on a path from the block that ends at end: its value there isn't its last.
static bool check_stored_last(Fragment *f, size_t end, uint32_t var)
{
	const XscModule *const m = f->l.m;
	bool *const seen = xsdk_xsc_alloc(f->l.x, m->id_limit);
	uint32_t *const labels = xsdk_xsc_alloc(f->l.x, (size_t)m->id_limit * sizeof *labels);
	if (!seen || !labels)
		return false;
	size_t start, count = 0;
	for (;;) {
		const XscInstr *const last = &m->instrs[end - 1];
		const uint32_t first = last->opcode == SPV_BRANCH_CONDITIONAL;
		const uint32_t branches = first ? 2 : last->opcode == SPV_BRANCH;
		for (uint32_t i = first; i < first + branches; i++) {
			const uint32_t label = xsdk_xsc_operand(last, i);
			if (label < m->id_limit && !seen[label])
				labels[count++] = label;
			if (label < m->id_limit)
				seen[label] = true;
		}
		do {
			if (!count)
				return true;
			block_span(m, labels[--count], &start, &end);
		} while (start == end);
		for (size_t i = start; i < end; i++) {
			bool part;
			if (stored_variable(m, &m->instrs[i], &part) == var)
				return xsdk_xsc_lower_refuse(&f->l, "%%%u stored again after an if/else arm assigns it", (unsigned)var);
		}
	}
}

static const Region *leaf(Fragment *f, uint32_t value)
{
	Region *const r = xsdk_xsc_alloc(f->l.x, sizeof *r);
	if (r)
		r->value = value;
	return r;
}

// An arm's last store to target, or with none given, to the one output or local it stores.
static bool leaf_region(Fragment *f, size_t start, size_t end, uint32_t target, const Region **out, uint32_t *found)
{
	const XscModule *const m = f->l.m;
	uint32_t chosen = target;
	bool several = false;
	uint32_t value = 0;
	for (size_t i = start; i < end; i++) {
		const XscInstr *const ins = &m->instrs[i];
		const uint32_t t = xsdk_xsc_operand(ins, 0);
		if (ins->opcode != SPV_STORE || (!target && t != f->out_vars[0] && !is_local(f, t)))
			continue;
		if (!chosen)
			chosen = t;
		several = several || t != chosen;
		if (t == chosen)
			value = xsdk_xsc_operand(ins, 1);
	}
	if (target && !value && target != f->out_vars[0])
		return xsdk_xsc_lower_refuse(&f->l, "if/else arm does not assign %%%u", (unsigned)target);
	if (!value || (!target && several))
		return xsdk_xsc_lower_refuse(&f->l, "if/else arm does not assign o_color");
	if (!check_stored_last(f, end, chosen))
		return false;
	*out = leaf(f, value);
	*found = chosen;
	return *out != NULL;
}

static bool region_at(Fragment *f, uint32_t label, uint32_t target, const Region **out, uint32_t *found);

// An if/else whose arms assign the same variable, nested ones as selects of selects.
static bool selection(Fragment *f, const XscInstr *brc, uint32_t target, const Region **out, uint32_t *found)
{
	XscLower *const l = &f->l;
	if (xsdk_xsc_operand_count(brc) != 3)
		return xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "a branch with weights");
	const Region *on_true, *on_false;
	uint32_t true_target, false_target;
	if (!region_at(f, xsdk_xsc_operand(brc, 1), target, &on_true, &true_target) ||
		!region_at(f, xsdk_xsc_operand(brc, 2), target ? target : true_target, &on_false, &false_target))
		return false;
	if (true_target != false_target)
		return xsdk_xsc_lower_refuse(l, "if/else arms assign different variables");
	const XscInstr *const cmp = xsdk_xsc_lower_result(l, xsdk_xsc_operand(brc, 0));
	Region *const r = cmp ? xsdk_xsc_alloc(l->x, sizeof *r) : NULL;
	if (!r)
		return false;
	*r = (Region){ cmp, 0, on_true, on_false };
	*out = r;
	*found = true_target;
	return true;
}

static bool region_in(Fragment *f, uint32_t label, uint32_t target, const Region **out, uint32_t *found)
{
	const XscModule *const m = f->l.m;
	size_t start, end;
	block_span(m, label, &start, &end);
	for (size_t i = start; i < end; i++) {
		if (m->instrs[i].opcode == SPV_BRANCH_CONDITIONAL)
			return selection(f, &m->instrs[i], target, out, found);
	}
	return leaf_region(f, start, end, target, out, found);
}

static bool region_at(Fragment *f, uint32_t label, uint32_t target, const Region **out, uint32_t *found)
{
	if (!xsdk_xsc_enter(&f->l))
		return false;
	const bool ok = region_in(f, label, target, out, found);
	f->l.depth--;
	return ok;
}

// A condition that isn't a comparison is a bool value, gl_FrontFacing's or a logical operation's: 1.0 where it holds.
static bool is_bool_value(const XscInstr *cmp)
{
	return cmp->opcode < FIRST_COMPARISON || cmp->opcode > LAST_COMPARISON;
}

static bool gather_condition(Fragment *f, const XscInstr *cmp)
{
	if (is_bool_value(cmp))
		return gather(f, cmp->result_id);
	return gather(f, xsdk_xsc_operand(cmp, 0)) && gather(f, xsdk_xsc_operand(cmp, 1));
}

static bool gather_region(Fragment *f, const Region *r)
{
	if (!r->cmp)
		return gather(f, r->value);
	return gather_condition(f, r->cmp) && gather_region(f, r->on_true) && gather_region(f, r->on_false);
}

// Each colour output's value, and what it reads.
static bool gather_output(Fragment *f)
{
	for (size_t i = 0; i < f->out_count; i++) {
		const uint32_t value = f->stores->value[f->out_vars[i]];
		if (!value && !i)
			return xsdk_xsc_lower_refuse(&f->l, "o_color never written");
		if (!value)
			return xsdk_xsc_lower_refuse(
				&f->l, "the colour output at location %lld never written", (long long)f->out_exports[i]);
		f->out_values[i] = value;
		if (!gather(f, value))
			return false;
	}
	return true;
}

static bool plan_kill(Fragment *f, const XscInstr *top, bool true_kills, bool false_kills)
{
	if (true_kills && false_kills)
		return xsdk_xsc_lower_refuse(&f->l, "if/discard kills both arms");
	f->kill_cmp = xsdk_xsc_lower_result(&f->l, xsdk_xsc_operand(top, 0));
	f->kill_on_true = true_kills;
	return f->kill_cmp && gather_condition(f, f->kill_cmp) && gather_output(f);
}

// The if/else's merge block, named by the OpSelectionMerge just before its branch.
static uint32_t merge_label(const XscModule *m, const XscInstr *top)
{
	if (!top)
		return 0;
	const size_t index = (size_t)(top - m->instrs);
	const XscInstr *const before = &m->instrs[index ? index - 1 : m->instr_count - 1];
	return before->opcode == SPV_SELECTION_MERGE ? xsdk_xsc_operand(before, 0) : 0;
}

// How many times var is stored, and whether its last store sits inside the module's if/else.
static uint32_t stores_of(const XscModule *m, const XscInstr *top, uint32_t var, bool *inside)
{
	uint32_t stores = 0;
	size_t at = 0;
	for (size_t i = 0; i < m->instr_count; i++) {
		if (m->instrs[i].opcode == SPV_STORE && xsdk_xsc_operand(&m->instrs[i], 0) == var) {
			stores++;
			at = i;
		}
	}
	const XscInstr *const merge = top ? xsdk_xsc_by_result(m, merge_label(m, top)) : NULL;
	*inside = top && (!merge || (at > (size_t)(top - m->instrs) && at < (size_t)(merge - m->instrs)));
	return stores;
}

// An if/else assigns the color itself, or a local the color reads after it merges.
static bool plan_selection(Fragment *f, const XscInstr *top)
{
	if (!selection(f, top, 0, &f->region, &f->region_target) || !gather_region(f, f->region))
		return false;
	if (f->region_target == f->out_vars[0])
		return true;
	if (!is_local(f, f->region_target))
		return xsdk_xsc_lower_refuse(&f->l, "if/else arms assign unsupported variable");
	bool inside;
	if (stores_of(f->l.m, top, f->out_vars[0], &inside) > 1)
		return xsdk_xsc_lower_refuse(&f->l, "o_color stored more than once beside an if/else that assigns a local");
	f->merged_local = f->region_target;
	// Its last store is one arm's, not its value, and the constant folds read no other place.
	f->l.local_store[f->merged_local] = 0;
	return gather_output(f);
}

// Whether a discard is past what the kill-if sees: it sees one that ends the first block of an arm of the module's one
// if/else, a block storing nothing, so the last store of each variable is what a pixel that lives leaves it.
static bool kill_unseen(const XscModule *m, const XscInstr *top)
{
	size_t branches = 0, kills = 0;
	uint32_t label = 0;
	bool stored = false;
	for (size_t i = 0; i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		label = ins->opcode == SPV_LABEL ? ins->result_id : label;
		stored = ins->opcode == SPV_STORE || (stored && ins->opcode != SPV_LABEL);
		branches += ins->opcode == SPV_BRANCH_CONDITIONAL;
		if (ins->opcode != SPV_KILL)
			continue;
		kills++;
		if (stored || !top || (label != xsdk_xsc_operand(top, 1) && label != xsdk_xsc_operand(top, 2)))
			return true;
	}
	return kills && branches > 1;
}

// The module's first if/else picks the shape: none, a discard, or a selection. Any other discard is the unroller's
// (xsc_compile.c, lower_pixel).
static bool plan(Fragment *f, const XscInstr *top)
{
	if (kill_unseen(f->l.m, top))
		return xsdk_xsc_lower_refuse(
			&f->l, "a discard beside another if/else, outside the kill-if's arms or after a store in one");
	if (!top)
		return gather_output(f);
	if (xsdk_xsc_operand_count(top) != 3)
		return xsdk_xsc_fail(f->l.x, XSDK_XSC_MALFORMED, "a branch with weights");
	const bool true_kills = has_kill(f->l.m, xsdk_xsc_operand(top, 1));
	const bool false_kills = has_kill(f->l.m, xsdk_xsc_operand(top, 2));
	if (true_kills || false_kills)
		return plan_kill(f, top, true_kills, false_kills);
	return plan_selection(f, top);
}

// gl_FragDepth's one store, outside the if/else, so every pixel exports what it holds.
static bool plan_depth(Fragment *f, const XscInstr *top)
{
	XscLower *const l = &f->l;
	const uint32_t var = l->si->frag_depth->vid;
	bool inside;
	const uint32_t stores = stores_of(l->m, top, var, &inside);
	if (stores != 1)
		return xsdk_xsc_lower_refuse(l, "gl_FragDepth stored %u times", (unsigned)stores);
	if (inside)
		return xsdk_xsc_lower_refuse(l, "gl_FragDepth stored inside an if/else");
	f->depth_value = f->stores->value[var];
	l->p->exports_depth = true;
	return gather(f, f->depth_value);
}

// A colour output's last whole store is taken for its value, so one also stored in part is the unroller's.
static bool stored_whole(Fragment *f)
{
	const XscModule *const m = f->l.m;
	for (size_t i = 0; i < m->instr_count; i++) {
		bool part;
		const uint32_t var = stored_variable(m, &m->instrs[i], &part);
		for (size_t j = 0; part && j < f->out_count; j++) {
			if (var == f->out_vars[j])
				return xsdk_xsc_lower_refuse(
					&f->l, "a store into part of the colour output at location %lld", (long long)f->out_exports[j]);
		}
	}
	return true;
}

// With several colour outputs, each is stored once outside any if/else too; an if/else may assign a local they read.
static bool plan_outputs(Fragment *f, const XscInstr *top)
{
	XscLower *const l = &f->l;
	if (top && !stored_whole(f))
		return false;
	for (size_t i = 0; i < f->out_count && f->out_count > 1; i++) {
		bool inside;
		const uint32_t stores = stores_of(l->m, top, f->out_vars[i], &inside);
		if (stores != 1)
			return xsdk_xsc_lower_refuse(l, "the colour output at location %lld stored %u times",
				(long long)f->out_exports[i], (unsigned)stores);
		if (inside)
			return xsdk_xsc_lower_refuse(
				l, "the colour output at location %lld stored inside an if/else", (long long)f->out_exports[i]);
	}
	return true;
}

static bool compared(XscLower *l, const XscInstr *cmp, bool swap, XscOrigin *a, XscOrigin *b)
{
	*a = xsdk_xsc_scalar_origin(l, xsdk_xsc_operand(cmp, 0));
	if (xsc_failed(l))
		return false;
	*b = xsdk_xsc_scalar_origin(l, xsdk_xsc_operand(cmp, 1));
	if (xsc_failed(l))
		return false;
	if (swap) {
		const XscOrigin t = *a;
		*a = *b;
		*b = t;
	}
	return true;
}

// A discard on a bool b, 1.0 or 0.0, kills where b > -b if it's taken where b holds, and where b == -b if not.
static bool emit_bool_kill(Fragment *f)
{
	XscLower *const l = &f->l;
	const XscOperand b = xsdk_xsc_lower_operand(l, f->kill_cmp->result_id);
	if (xsc_failed(l))
		return false;
	const int64_t op = f->kill_on_true ? XSC_VECTOR_KILL_GT : XSC_VECTOR_KILL_EQ;
	return xsc_emit2(l, op, xsc_plain(b), xsc_negated(b), 0, false, 0);
}

static bool emit_kill(Fragment *f)
{
	XscLower *const l = &f->l;
	if (is_bool_value(f->kill_cmp))
		return emit_bool_kill(f);
	const XscComparison *const c = xsdk_xsc_comparison(f->kill_cmp->opcode);
	char name[16];
	if (!c)
		return xsdk_xsc_lower_refuse(
			l, "v1: unsupported discard comparison %s", xsdk_xsc_op_name(f->kill_cmp->opcode, name, sizeof name));
	const int64_t op = f->kill_on_true ? c->kill_true : c->kill_false;
	XscOrigin a, b;
	if (!compared(l, f->kill_cmp, f->kill_on_true ? c->kill_true_swap : c->kill_false_swap, &a, &b))
		return false;
	return xsc_emit2(
		l, op, xsc_src(a.o, false, origin_swizzle(a)), xsc_src(b.o, false, origin_swizzle(b)), 0, false, 0);
}

static bool emit_region(Fragment *f, const Region *region, int64_t dst, bool export_);

// A leaf through operand(), which takes no extra mov, or where it refuses, say a general construct, spilled to a temp.
static XscOperand region_value(Fragment *f, const Region *region)
{
	XscLower *const l = &f->l;
	if (region->cmp) {
		const int64_t r = xsdk_xsc_fresh(l);
		return emit_region(f, region, r, false) ? xsc_reg(r) : (XscOperand){ 0 };
	}
	const XscOperand o = xsdk_xsc_lower_operand(l, region->value);
	if (l->x->status != XSDK_XSC_REFUSED)
		return o;
	l->x->status = XSDK_XSC_OK;
	l->x->message[0] = '\0';
	const int64_t r = xsdk_xsc_fresh(l);
	return xsdk_xsc_emit_value(l, region->value, r, false, false) ? xsc_reg(r) : (XscOperand){ 0 };
}

// cnd(b > 0, the true arm's value, the false arm's), for a bool b, 1.0 where it holds.
static bool emit_bool_region(Fragment *f, const Region *region, int64_t dst, bool export_)
{
	XscLower *const l = &f->l;
	const XscOperand b = xsdk_xsc_lower_operand(l, region->cmp->result_id);
	if (xsc_failed(l))
		return false;
	const XscOperand tv = region_value(f, region->on_true);
	if (xsc_failed(l))
		return false;
	const XscOperand fv = region_value(f, region->on_false);
	if (xsc_failed(l))
		return false;
	return xsc_emit3(l, XSC_VECTOR_CND_GT, xsc_plain(b), xsc_plain(tv), xsc_plain(fv), dst, export_, 0xF);
}

// cnd(a - b, the true arm's value, the false arm's).
static bool emit_region(Fragment *f, const Region *region, int64_t dst, bool export_)
{
	XscLower *const l = &f->l;
	if (!region->cmp)
		return xsdk_xsc_emit_value(l, region->value, dst, export_, false);
	if (is_bool_value(region->cmp))
		return emit_bool_region(f, region, dst, export_);
	const XscComparison *const c = xsdk_xsc_comparison(region->cmp->opcode);
	char name[16];
	if (!c)
		return xsdk_xsc_lower_refuse(
			l, "v1: unsupported comparison %s", xsdk_xsc_op_name(region->cmp->opcode, name, sizeof name));
	XscOrigin a, b;
	if (!compared(l, region->cmp, c->cnd_swap_operands, &a, &b))
		return false;
	const Region *const on_true = c->cnd_swap_arms ? region->on_false : region->on_true;
	const Region *const on_false = c->cnd_swap_arms ? region->on_true : region->on_false;
	const int64_t d = xsdk_xsc_fresh(l);
	if (!xsc_emit2(l, XSC_VECTOR_ADD, xsc_src(a.o, false, origin_swizzle(a)), xsc_src(b.o, true, origin_swizzle(b)), d,
			false, 0xF))
		return false;
	const XscOperand tv = region_value(f, on_true);
	if (xsc_failed(l))
		return false;
	XscOperand fv = region_value(f, on_false);
	if (xsc_failed(l))
		return false;
	// cnd takes one constant register.
	if (tv.kind == XSC_OPERAND_CONST && fv.kind == XSC_OPERAND_CONST) {
		fv = xsdk_xsc_to_reg(l, fv);
		if (xsc_failed(l))
			return false;
	}
	return xsc_emit3(l, c->cnd, xsc_temp(d), xsc_plain(tv), xsc_plain(fv), dst, export_, 0xF);
}

static bool emit_output(Fragment *f)
{
	XscLower *const l = &f->l;
	if (f->kill_cmp && !emit_kill(f))
		return false;
	if (f->region && f->region_target == f->out_vars[0])
		return emit_region(f, f->region, f->out_exports[0], true);
	if (f->region) {
		const int64_t r = xsdk_xsc_fresh(l);
		if (!emit_region(f, f->region, r, false))
			return false;
		l->local_values[f->merged_local] = xsc_reg(r);
	}
	for (size_t i = 0; i < f->out_count; i++) {
		if (!xsdk_xsc_emit_value(l, f->out_values[i], f->out_exports[i], true, false))
			return false;
	}
	return true;
}

static bool emit_depth(Fragment *f)
{
	if (!f->depth_value)
		return true;
	XscLower *const l = &f->l;
	const XscOrigin depth = xsdk_xsc_scalar_origin(l, f->depth_value);
	if (xsc_failed(l))
		return false;
	return xsdk_xsc_emit_copy(l, depth.o, EXPORT_DEPTH, true, false, origin_swizzle(depth), WRITE_X, false) != XSC_NONE;
}

// xsdk writes gl_FragCoord's constant with its whole group of 4, so a shader reading it keeps its own below the group.
static bool below_frag_coord_group(XscLower *l)
{
	const int64_t group = XSDK_XSC_FRAG_COORD_CONSTANT & ~3;
	if ((!l->si->frag_coord && !l->si->vpos) || l->lit_base <= group)
		return true;
	return xsdk_xsc_lower_refuse(l, "gl_FragCoord with constants from c%lld on, which xsdk keeps", (long long)group);
}

static bool add_constants(Fragment *f, XscConstants *constants)
{
	XscLower *const l = &f->l;
	for (size_t i = 1; i < f->slot_count; i++) {
		const int64_t slot = f->slots[i];
		size_t j = i;
		for (; j > 0 && f->slots[j - 1] > slot; j--)
			f->slots[j] = f->slots[j - 1];
		f->slots[j] = slot;
	}
	for (size_t i = 0; i < f->slot_count; i++) {
		const XscConstant c = xsdk_xsc_sampler_constant(l, f->slots[i]);
		if (!c.name || !xsdk_xsc_add_constant(l->x, constants, c))
			return false;
	}
	return xsdk_xsc_uniform_constants(l, constants, false) && xsdk_xsc_literal_constants(l, constants);
}

// The colour outputs in order of location, each its export, and the container's mask of them
// (XenosRecomp:XenosRecomp/shader.h:80-92).
static bool find_outputs(Fragment *f)
{
	XscLower *const l = &f->l;
	const XscInterface *const si = l->si;
	if (!si->color_out_count)
		return xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "list index out of range");
	for (size_t i = 0; i < si->color_out_count; i++) {
		const int64_t location = si->color_out[i].a;
		if (location >= COLOR_OUTPUTS)
			return xsdk_xsc_lower_refuse(l, "a colour output at location %lld, past oC3", (long long)location);
		if (l->p->color_outputs >> location & 1)
			return xsdk_xsc_lower_refuse(l, "two colour outputs at location %lld", (long long)location);
		l->p->color_outputs |= 1u << location;
		size_t at = f->out_count++;
		for (; at > 0 && f->out_exports[at - 1] > location; at--) {
			f->out_vars[at] = f->out_vars[at - 1];
			f->out_exports[at] = f->out_exports[at - 1];
		}
		f->out_vars[at] = si->color_out[i].var->vid;
		f->out_exports[at] = location;
	}
	return true;
}

// The interpolators from r0, then the pixel parameters past them for gl_FragCoord, gl_FrontFacing and gl_PointCoord;
// the highest register they take.
static bool declare_inputs(Xsc *x, const XscModule *m, const XscType *types, XscProgram *p, const XscInterface *si,
	int64_t *highest, int64_t *param_reg)
{
	*highest = -1;
	*param_reg = XSC_NONE;
	for (size_t i = 0; i < si->interp_in_count; i++) {
		const XscVarUse *const use = &si->interp_in[i];
		// A GLSL shader's locations may skip some, as its vertex shader's do (exported_interpolators): each one skipped
		// takes its register unread, so the next is interpolated from its own location's export.
		while ((int64_t)p->interpolator_count < (int64_t)use->a) {
			if (!xsdk_xsc_program_input(x, p, (int64_t)p->interpolator_count, XSC_USAGE_TEXCOORD, false))
				return false;
		}
		if (!xsdk_xsc_program_input(x, p, use->a, use->b, xsdk_xsc_decoration(m, use->var->vid, SPV_DEC_FLAT) != NULL))
			return false;
		if ((int64_t)use->a > *highest)
			*highest = use->a;
	}
	if (!si->frag_coord && !si->front_facing && !si->point_coord && !si->vpos && !si->vface)
		return true;
	bool depth = false;
	if (si->frag_coord && !reads_depth(x, m, types, si->frag_coord, &depth))
		return false;
	if (depth)
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "gl_FragCoord.zw: the pixel parameters hold no depth (v1)");
	*param_reg = *highest + 1;
	*highest = *param_reg;
	return xsdk_xsc_program_pixel_parameters(x, p, *param_reg);
}

static bool lower_body(Fragment *f, int64_t param_reg, XscConstants *constants, XscLowered *out)
{
	XscLower *const l = &f->l;
	const XscInterface *const si = l->si;
	// A matrix's columns follow its first (xsc_resolve.c, add_varying).
	for (size_t i = si->interp_in_count; i-- > 0;)
		l->inputs[si->interp_in[i].var->vid] = si->interp_in[i].a;
	if (si->frag_coord && !frag_coord_register(l, si, param_reg))
		return false;
	if (si->front_facing && !front_facing_register(l, si, param_reg))
		return false;
	if (si->point_coord && !point_coord_register(l, si, param_reg))
		return false;
	if (si->vpos && !vpos_register(l, si, param_reg))
		return false;
	if (si->vface && !vface_register(l, si, param_reg))
		return false;
	if (!find_outputs(f))
		return false;
	const XscInstr *top = NULL;
	for (size_t i = 0; !top && i < l->m->instr_count; i++)
		top = l->m->instrs[i].opcode == SPV_BRANCH_CONDITIONAL ? &l->m->instrs[i] : NULL;
	if (!plan_outputs(f, top) || !plan(f, top) || (si->frag_depth && !plan_depth(f, top)) ||
		!xsdk_xsc_check_local_stores(l->x, l->m, f->locals, f->merged_local, merge_label(l->m, top)))
		return false;
	return xsdk_xsc_program_alloc(l->x, l->p, XSC_ALLOC_COLORS) && emit_output(f) && emit_depth(f) &&
		below_frag_coord_group(l) && add_constants(f, constants) &&
		xsdk_xsc_program_finish(
			l->x, l->p, constants->items, constants->count, &out->container, &out->container_bytes) &&
		xsdk_xsc_literal_needs(l, out) && xsdk_xsc_loop_needs(l, out);
}

bool xsdk_xsc_lower_fragment(
	Xsc *x, const XscModule *m, const XsdkXscOptions *options, XscInterface *si, XscLowered *out)
{
	if (!xsdk_xsc_resolve_interface(x, m, si))
		return false;
	if (!si->pixel)
		return xsdk_xsc_fail(x, XSDK_XSC_REFUSED, "lower_fragment called on non-pixel module");
	const XscType *const types = xsdk_xsc_resolve_types(x, m);
	XscStores stores;
	XscProgram p;
	if (!types || !xsdk_xsc_store_map(x, m, &stores) || !xsdk_xsc_program_init(x, &p, true, options->pixel_registers))
		return false;
	p.optimize = options->optimize;
	// Temps run past r63 till the allocator packs them.
	p.whole_sources = true;
	p.group_fetches = options->group_fetches;
	int64_t highest, param_reg;
	if (!declare_inputs(x, m, types, &p, si, &highest, &param_reg))
		return false;
	Fragment f = { .stores = &stores };
	f.locals = xsdk_xsc_local_vars(x, m, 0, m->instr_count);
	f.gathered = xsdk_xsc_alloc(x, m->id_limit);
	if (!f.locals || !f.gathered ||
		!xsdk_xsc_lower_init(x, &f.l, m, si, &p, types, false, highest + 1, xsdk_xsc_literal_base(si)))
		return false;
	xsdk_xsc_fill_local_store(&f.l, &stores, f.locals);
	XscConstants constants = { 0 };
	return lower_body(&f, param_reg, &constants, out);
}
