#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "xsc_lower.h"

// Values lowered to instructions, as xenos-toolchain/xsc/lower.py's ValueLowerer emits them; each function names the
// method it follows.

enum {
	TEXT_BYTES = 128,
	OP_U_DIV = 134,
	OP_U_MOD = 137,
	OP_S_MOD = 139,
	OP_ANY = 154,
	OP_ALL = 155,
	OP_LOGICAL_OR = 166,
	OP_LOGICAL_AND = 167,
	OP_LOGICAL_NOT = 168,
	OP_SHIFT_RIGHT_LOGICAL = 194,
	OP_SHIFT_RIGHT_ARITHMETIC = 195,
	OP_SHIFT_LEFT_LOGICAL = 196,
	OP_BITWISE_AND = 199,
	OP_NOT = 200,
	INT_BITS = 32,
	GLSL_MATRIX_INVERSE = 34,
	// A fetch's destination swizzle writes 0 or 1 in a lane (xenia:src/xenia/gpu/ucode.h:677-692).
	FETCH_ZERO = 4,
	FETCH_ONE = 5,
};

// A shuffle's component with no value (SPIR-V 1.0, section 3.32.12, OpVectorShuffle).
static const uint32_t UNDEFINED_COMPONENT = 0xFFFFFFFFu;

bool xsdk_xsc_lower_refuse(XscLower *l, const char *format, ...)
{
	char text[XSDK_XSC_MESSAGE_BYTES];
	va_list args;
	va_start(args, format);
	(void)vsnprintf(text, sizeof text, format, args);
	va_end(args);
	return xsdk_xsc_fail(l->x, XSDK_XSC_REFUSED, "%s", text);
}

static bool fill_operands(Xsc *x, XscOperand **out, uint32_t count)
{
	*out = xsdk_xsc_alloc(x, (size_t)count * sizeof **out);
	return *out != NULL;
}

static bool fill_regs(Xsc *x, int64_t **out, uint32_t count)
{
	*out = xsdk_xsc_alloc(x, (size_t)count * sizeof **out);
	for (uint32_t i = 0; *out && i < count; i++)
		(*out)[i] = XSC_NONE;
	return *out != NULL;
}

// Whether id is made in the pass of a hardware loop other than loop.
static bool in_other_pass(const XscModule *m, int32_t loop, uint32_t id)
{
	for (size_t i = 0; i < m->loop_count; i++) {
		if ((int32_t)i != loop && id >= m->loops[i].first && id < m->loops[i].end)
			return true;
	}
	return false;
}

// Marks what reads a value at the top of a pass, or a loop's value after it inside another's pass, in one walk, as the
// unroller makes each value after what it reads. A constant's or variable's operands are no values.
static bool mark_pass_work(Xsc *x, XscLower *l)
{
	const XscModule *const m = l->m;
	l->pass_work = xsdk_xsc_alloc(x, m->id_limit);
	for (size_t i = 0; l->pass_work && i < m->instr_count; i++) {
		const XscInstr *const ins = &m->instrs[i];
		const uint32_t id = ins->result_id;
		if (!id || id >= m->id_limit || ins->opcode == SPV_CONSTANT || ins->opcode == SPV_VARIABLE)
			continue;
		bool work = ins->opcode == XSC_OP_LOOP_PHI ||
			(ins->opcode == XSC_OP_LOOP_RESULT && in_other_pass(m, l->loop_of[id], id));
		uint32_t count;
		const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
		for (uint32_t k = 0; !work && k < count; k++)
			work = xsdk_xsc_id_operand(ins->opcode, k) && ops[k] < m->id_limit && l->pass_work[ops[k]];
		l->pass_work[id] = work;
	}
	return l->pass_work != NULL;
}

bool xsdk_xsc_lower_init(Xsc *x, XscLower *l, const XscModule *m, const XscInterface *si, XscProgram *p,
	const XscType *types, bool vertex, int64_t first_reg, int64_t literal_base)
{
	memset(l, 0, sizeof *l);
	l->x = x;
	l->m = m;
	l->si = si;
	l->p = p;
	l->types = types;
	l->vertex = vertex;
	l->next_reg = first_reg;
	l->lit_base = literal_base;
	p->literal_base = literal_base;
	const uint32_t n = m->id_limit;
	l->matrix_cache = xsdk_xsc_alloc(x, (size_t)n * sizeof *l->matrix_cache);
	l->col_major = xsdk_xsc_alloc(x, n);
	l->local_store = xsdk_xsc_alloc(x, (size_t)n * sizeof *l->local_store);
	l->seen = xsdk_xsc_alloc(x, n);
	l->merge_branch = xsdk_xsc_alloc(x, (size_t)n * sizeof *l->merge_branch);
	for (uint32_t id = 0; l->merge_branch && id < n; id++)
		l->merge_branch[id] = -1;
	for (size_t i = 0; l->merge_branch && i < m->merge_count; i++) {
		if (m->merges[i].select < n)
			l->merge_branch[m->merges[i].select] = (int32_t)m->merges[i].branch;
	}
	l->loop_of = xsdk_xsc_alloc(x, (size_t)n * sizeof *l->loop_of);
	l->carried_of = xsdk_xsc_alloc(x, (size_t)n * sizeof *l->carried_of);
	l->loop_done = xsdk_xsc_alloc(x, m->loop_count + 1);
	for (uint32_t id = 0; l->loop_of && l->carried_of && id < n; id++)
		l->loop_of[id] = l->carried_of[id] = -1;
	for (size_t i = 0; l->loop_of && l->carried_of && i < m->loop_count; i++) {
		const XscHardwareLoop *const loop = &m->loops[i];
		const uint32_t counter[2] = { loop->counter, loop->counter_result };
		for (int k = 0; k < 2; k++) {
			if (counter[k] < n)
				l->loop_of[counter[k]] = (int32_t)i;
		}
		for (size_t c = loop->carried_first; c < loop->carried_first + loop->carried_count; c++) {
			const uint32_t ids[2] = { m->carried[c].phi, m->carried[c].result };
			for (int k = 0; k < 2; k++) {
				if (ids[k] < n) {
					l->loop_of[ids[k]] = (int32_t)i;
					l->carried_of[ids[k]] = (int32_t)c;
				}
			}
		}
	}
	const uint32_t branches = (uint32_t)m->branch_count + 1;
	l->branch_cnd = xsdk_xsc_alloc(x, branches * sizeof *l->branch_cnd);
	l->branch_swap = xsdk_xsc_alloc(x, branches);
	l->branch_done = xsdk_xsc_alloc(x, branches);
	l->slot_read = xsdk_xsc_alloc(x, si->constant_count + 1);
	return l->slot_read && fill_operands(x, &l->op_cache, n) && fill_operands(x, &l->local_values, n) &&
		fill_regs(x, &l->inputs, n) && fill_regs(x, &l->sample_reg, n) && fill_regs(x, &l->deriv_reg, n) &&
		l->matrix_cache && l->col_major && l->local_store && l->seen && l->merge_branch &&
		fill_operands(x, &l->branch_test, branches) && l->branch_cnd && l->branch_swap && l->branch_done &&
		l->loop_of && l->carried_of && l->loop_done &&
		(!(m->branch_count || m->loop_count) || xsdk_xsc_find_varying(l)) && (!m->loop_count || mark_pass_work(x, l));
}

// An SSA id's instruction, failing where no instruction xost reads makes it, as Python's by_result[ssa] would.
const XscInstr *xsdk_xsc_lower_result(XscLower *l, uint32_t ssa)
{
	const XscInstr *const ins = xsdk_xsc_by_result(l->m, ssa);
	if (!ins)
		xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "%%%u: no instruction xost reads makes it", (unsigned)ssa);
	return ins;
}

int64_t xsdk_xsc_fresh(XscLower *l)
{
	return l->next_reg++;
}

const XscType *xsdk_xsc_result_type(XscLower *l, uint32_t ssa)
{
	const XscInstr *const ins = xsdk_xsc_by_result(l->m, ssa);
	return ins ? xsdk_xsc_type(l->m, l->types, ins->result_type) : NULL;
}

int64_t xsdk_xsc_vec_size(XscLower *l, uint32_t ssa)
{
	if (!xsdk_xsc_lower_result(l, ssa))
		return 1;
	const XscType *const t = xsdk_xsc_result_type(l, ssa);
	return t && t->kind == XSC_TYPE_VECTOR ? t->count : 1;
}

// A scalar constant's value: a float's, or an int's number, as the registers hold ints as floats.
double xsdk_xsc_scalar_const(XscLower *l, uint32_t ssa)
{
	const XscInstr *const ins = xsdk_xsc_lower_result(l, ssa);
	if (!ins)
		return 0;
	const uint32_t literal = xsdk_xsc_operand(ins, 0);
	const XscInstr *const type = xsdk_xsc_by_result(l->m, ins->result_type);
	if (!type || type->opcode != SPV_TYPE_INT)
		return xsdk_xsc_float_bits(literal);
	return xsdk_xsc_operand(type, 1) ? (double)(int32_t)literal : (double)literal;
}

static bool is_zero(double v)
{
	return v == 0.0;
}

static bool is_one(double v)
{
	return v == 1.0;
}

static XscTypeKind result_kind(XscLower *l, uint32_t ssa)
{
	const XscType *const t = xsdk_xsc_result_type(l, ssa);
	return t ? t->kind : XSC_TYPE_NONE;
}

// Marks an id visited, false if it was already: lower.py's seen set, shared down a fold's recursion.
static bool visit(XscLower *l, uint32_t ssa)
{
	if (ssa >= l->m->id_limit)
		return true;
	if (l->seen[ssa])
		return false;
	if (!xsdk_xsc_room(l->x, &l->seen_ids, l->seen_count, &l->seen_capacity, sizeof *l->seen_ids))
		return false;
	l->seen[ssa] = true;
	l->seen_ids[l->seen_count++] = ssa;
	return true;
}

static void forget_visits(XscLower *l)
{
	for (size_t i = 0; i < l->seen_count; i++)
		l->seen[l->seen_ids[i]] = false;
	l->seen_count = 0;
}

static int64_t signed_literal(uint32_t literal)
{
	return literal >= 0x80000000u ? (int64_t)literal - 0x100000000LL : literal;
}

static bool int_fold(XscLower *l, uint32_t ssa, int64_t *value);
static bool float_fold(XscLower *l, uint32_t ssa, double *value);

// A folded signed int, or false where it's data-dependent (lower.py int_const).
static bool int_fold_at(XscLower *l, uint32_t ssa, int64_t *value)
{
	if (!visit(l, ssa))
		return false;
	const XscInstr *const ins = xsdk_xsc_by_result(l->m, ssa);
	if (!ins)
		return false;
	const uint32_t op = ins->opcode;
	if (op == SPV_LOAD) {
		const uint32_t src = xsdk_xsc_operand(ins, 0);
		return src < l->m->id_limit && l->local_store[src] && int_fold(l, l->local_store[src], value);
	}
	if (op == SPV_CONSTANT && result_kind(l, ssa) == XSC_TYPE_INT) {
		*value = signed_literal(xsdk_xsc_operand(ins, 0));
		return true;
	}
	if (op == SPV_CONVERT_F_TO_S) {
		double v;
		if (!float_fold(l, xsdk_xsc_operand(ins, 0), &v))
			return false;
		// Python's int() of an infinity or NaN raises.
		if (!isfinite(v))
			return xsdk_xsc_fail(
				l->x, XSDK_XSC_MALFORMED, "cannot convert float %s to integer", isnan(v) ? "NaN" : "infinity");
		*value = (int64_t)v;
		return true;
	}
	if (op != SPV_I_ADD && op != SPV_I_SUB && op != SPV_I_MUL && op != SPV_S_DIV)
		return false;
	int64_t a, b;
	if (!int_fold(l, xsdk_xsc_operand(ins, 0), &a) || !int_fold(l, xsdk_xsc_operand(ins, 1), &b))
		return false;
	if (op == SPV_I_ADD)
		*value = a + b;
	else if (op == SPV_I_SUB)
		*value = a - b;
	else if (op == SPV_I_MUL)
		*value = a * b;
	else
		*value = b != 0 ? (int64_t)((double)a / (double)b) : 0;
	return true;
}

// A folded float, or false where it's data-dependent (lower.py float_const).
static bool float_fold_at(XscLower *l, uint32_t ssa, double *value)
{
	if (!visit(l, ssa))
		return false;
	const XscInstr *const ins = xsdk_xsc_by_result(l->m, ssa);
	if (!ins)
		return false;
	const uint32_t op = ins->opcode;
	if (op == SPV_LOAD) {
		const uint32_t src = xsdk_xsc_operand(ins, 0);
		return src < l->m->id_limit && l->local_store[src] && float_fold(l, l->local_store[src], value);
	}
	if (op == SPV_CONSTANT && result_kind(l, ssa) == XSC_TYPE_FLOAT) {
		*value = xsdk_xsc_scalar_const(l, ssa);
		return true;
	}
	if (op == SPV_CONVERT_S_TO_F) {
		int64_t v;
		if (!int_fold(l, xsdk_xsc_operand(ins, 0), &v))
			return false;
		*value = (double)v;
		return true;
	}
	if (op == SPV_F_NEGATE) {
		if (!float_fold(l, xsdk_xsc_operand(ins, 0), value))
			return false;
		*value = -*value;
		return true;
	}
	if (op != SPV_F_ADD && op != SPV_F_SUB && op != SPV_F_MUL && op != SPV_F_DIV)
		return false;
	double a, b;
	if (!float_fold(l, xsdk_xsc_operand(ins, 0), &a) || !float_fold(l, xsdk_xsc_operand(ins, 1), &b))
		return false;
	if (op == SPV_F_ADD)
		*value = a + b;
	else if (op == SPV_F_SUB)
		*value = a - b;
	else if (op == SPV_F_MUL)
		*value = a * b;
	else
		*value = b != 0.0 ? a / b : 0.0;
	return true;
}

static bool int_fold(XscLower *l, uint32_t ssa, int64_t *value)
{
	if (!xsdk_xsc_enter(l))
		return false;
	const bool folded = int_fold_at(l, ssa, value);
	l->depth--;
	return folded;
}

static bool float_fold(XscLower *l, uint32_t ssa, double *value)
{
	if (!xsdk_xsc_enter(l))
		return false;
	const bool folded = float_fold_at(l, ssa, value);
	l->depth--;
	return folded;
}

bool xsdk_xsc_int_const(XscLower *l, uint32_t ssa, int64_t *value)
{
	const bool folded = int_fold(l, ssa, value);
	forget_visits(l);
	return folded;
}

bool xsdk_xsc_float_const(XscLower *l, uint32_t ssa, double *value)
{
	const bool folded = float_fold(l, ssa, value);
	forget_visits(l);
	return folded;
}

bool xsdk_xsc_float_const01(XscLower *l, uint32_t ssa, double *value)
{
	return xsdk_xsc_float_const(l, ssa, value) && (is_zero(*value) || is_one(*value));
}

// A constant vector's components, at most 4 used (lower.py const_vector); its count, or -1 if it isn't one.
static int const_vector(XscLower *l, uint32_t ssa, double *vals, int capacity)
{
	const XscInstr *const ins = xsdk_xsc_by_result(l->m, ssa);
	if (!ins)
		return -1;
	if (ins->opcode == SPV_CONSTANT && result_kind(l, ssa) == XSC_TYPE_FLOAT) {
		vals[0] = xsdk_xsc_scalar_const(l, ssa);
		return 1;
	}
	if (ins->opcode != SPV_CONSTANT_COMPOSITE && ins->opcode != SPV_COMPOSITE_CONSTRUCT)
		return -1;
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	int n = 0;
	for (uint32_t i = 0; i < count; i++) {
		double v;
		if (ins->opcode == SPV_CONSTANT_COMPOSITE) {
			const XscInstr *const ci = xsdk_xsc_by_result(l->m, ops[i]);
			if (!ci || ci->opcode != SPV_CONSTANT)
				return -1;
			v = xsdk_xsc_scalar_const(l, ops[i]);
		} else if (!xsdk_xsc_float_const(l, ops[i], &v)) {
			return -1;
		}
		if (n < capacity)
			vals[n] = v;
		n++;
	}
	return n;
}

enum {
	CONST_VECTOR_CAPACITY = 16,
};

bool xsdk_xsc_splat_const(XscLower *l, uint32_t ssa, double *value)
{
	if (xsdk_xsc_vec_size(l, ssa) == 1)
		return xsdk_xsc_float_const(l, ssa, value);
	double vals[CONST_VECTOR_CAPACITY];
	const int count = const_vector(l, ssa, vals, CONST_VECTOR_CAPACITY);
	if (count < 1 || count > CONST_VECTOR_CAPACITY)
		return false;
	for (int i = 1; i < count; i++) {
		if (vals[i] != vals[0])
			return false;
	}
	*value = vals[0];
	return true;
}

// The component a constant one-hot vector picks (lower.py axis_component), or -1.
static int64_t axis_component(XscLower *l, uint32_t ssa)
{
	double vals[CONST_VECTOR_CAPACITY];
	const int count = const_vector(l, ssa, vals, CONST_VECTOR_CAPACITY);
	if (count < 0)
		return -1;
	const int64_t n = xsdk_xsc_vec_size(l, ssa);
	if (count < n || n > CONST_VECTOR_CAPACITY)
		return -1;
	int64_t axis = -1;
	int ones = 0;
	for (int64_t i = 0; i < n; i++) {
		if (is_one(vals[i])) {
			axis = i;
			ones++;
		}
	}
	if (ones != 1)
		return -1;
	for (int64_t i = 0; i < n; i++) {
		if (i != axis && !is_zero(vals[i]))
			return -1;
	}
	return axis;
}

int64_t xsdk_xsc_swz(const int64_t *idxs, size_t count)
{
	int64_t out = 0;
	for (size_t p = 0; p < count; p++)
		out += ((idxs[p] - (int64_t)p) & 3) << (2 * p);
	return out;
}

int64_t xsdk_xsc_bsw(int64_t c)
{
	int64_t out = 0;
	for (int64_t p = 0; p < 4; p++)
		out += ((c - p) & 3) << (2 * p);
	return out;
}

// The next literal register, holding value, its 32-bit floats key.
static int64_t new_literal(XscLower *l, const double value[4], const double key[4])
{
	size_t capacity = l->pool_capacity;
	if (!xsdk_xsc_room(l->x, &l->pool, l->pool_count, &capacity, sizeof *l->pool))
		return XSC_NONE;
	l->pool_capacity = capacity;
	if (!xsdk_xsc_room(l->x, &l->pool_keys, l->pool_count, &l->pool_key_capacity, 4 * sizeof *l->pool_keys))
		return XSC_NONE;
	const int64_t reg = l->lit_base++;
	memcpy(&l->pool_keys[4 * l->pool_count], key, 4 * sizeof *key);
	l->pool[l->pool_count].reg = reg;
	memcpy(l->pool[l->pool_count].value, value, sizeof l->pool[l->pool_count].value);
	l->pool_count++;
	l->p->literals = l->pool_keys;
	l->p->literal_count = l->pool_count;
	return reg;
}

// A register holding value4, pooled by the 32-bit floats the register holds, bit for bit: values folding in doubles
// left a hair apart share one, and values the register tells apart, 1e-10 and 0 or -0 and 0, don't.
int64_t xsdk_xsc_literal_reg(XscLower *l, const double value[4])
{
	double key[4];
	for (int i = 0; i < 4; i++)
		key[i] = (float)value[i];
	for (size_t i = 0; i < l->pool_count; i++) {
		if (!memcmp(&l->pool_keys[4 * i], key, sizeof key))
			return l->pool[i].reg;
	}
	return new_literal(l, value, key);
}

int64_t xsdk_xsc_literal_splat(XscLower *l, double value)
{
	const double four[4] = { value, value, value, value };
	return xsdk_xsc_literal_reg(l, four);
}

// One literal register for each element of a constant array, in order, so a0 can index them as a block's array: a
// float's or an int's in every component, a vector's in its own. Made once an array.
int64_t xsdk_xsc_literal_array(XscLower *l, uint32_t array)
{
	if (!l->literal_arrays) {
		l->literal_arrays = xsdk_xsc_alloc(l->x, (size_t)l->m->id_limit * sizeof *l->literal_arrays);
		for (uint32_t id = 0; l->literal_arrays && id < l->m->id_limit; id++)
			l->literal_arrays[id] = XSC_NONE;
		if (!l->literal_arrays)
			return XSC_NONE;
	}
	if (l->literal_arrays[array] != XSC_NONE)
		return l->literal_arrays[array];
	uint32_t count;
	const uint32_t *const elements = xsdk_xsc_operands(xsdk_xsc_by_result(l->m, array), &count);
	const int64_t first = l->lit_base;
	for (uint32_t i = 0; i < count; i++) {
		double value[4] = { 0, 0, 0, 0 };
		int64_t whole;
		int n = const_vector(l, elements[i], value, 4);
		if (n < 0 && xsdk_xsc_int_const(l, elements[i], &whole)) {
			value[0] = (double)whole;
			n = 1;
		}
		if (n < 1 || n > 4) {
			xsdk_xsc_lower_refuse(l, "a constant array of other than floats, ints or their vectors (v1)");
			return XSC_NONE;
		}
		for (int k = n; n == 1 && k < 4; k++)
			value[k] = value[0];
		double key[4];
		for (int k = 0; k < 4; k++)
			key[k] = (float)value[k];
		if (new_literal(l, value, key) == XSC_NONE)
			return XSC_NONE;
	}
	l->literal_arrays[array] = first;
	return first;
}

static bool operand_equal(XscOperand a, XscOperand b)
{
	if (a.kind != b.kind)
		return false;
	if (a.kind != XSC_OPERAND_MAT)
		return a.value == b.value;
	if (a.mat->count != b.mat->count)
		return false;
	for (size_t i = 0; i < a.mat->count; i++) {
		if (!operand_equal(a.mat->rows[i], b.mat->rows[i]))
			return false;
	}
	return true;
}

static bool set_src(XscLower *l, XscAlu *f, int n, XscOperand o, bool negate, int64_t swizzle)
{
	if (o.kind == XSC_OPERAND_MAT || o.kind == XSC_OPERAND_NONE)
		return xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "a matrix used as one register");
	f->src_reg[n - 1] = o.value;
	f->src_is_temp[n - 1] = o.kind == XSC_OPERAND_REG;
	f->src_swizzle[n - 1] = swizzle;
	f->src_negate[n - 1] = negate;
	return true;
}

bool xsdk_xsc_emit_alu(XscLower *l, const XscAlu *f)
{
	return xsdk_xsc_program_alu(l->x, l->p, f) != NULL;
}

// One instruction, one constant register at most: the others go through temps first (lower.py emit).
bool xsdk_xsc_emit(
	XscLower *l, int64_t opcode, const XscSrc *ops, size_t count, int64_t dst, bool export_, int64_t mask, bool clamp)
{
	XscSrc local[3];
	memcpy(local, ops, count * sizeof *ops);
	int64_t lowest = 0;
	size_t distinct = 0;
	int64_t seen[3];
	for (size_t i = 0; i < count; i++) {
		if (local[i].o.kind != XSC_OPERAND_CONST)
			continue;
		bool known = false;
		for (size_t j = 0; j < distinct; j++)
			known = known || seen[j] == local[i].o.value;
		if (known)
			continue;
		seen[distinct++] = local[i].o.value;
		if (distinct == 1 || local[i].o.value < lowest)
			lowest = local[i].o.value;
	}
	for (size_t i = 0; distinct > 1 && i < count; i++) {
		if (local[i].o.kind == XSC_OPERAND_CONST && local[i].o.value != lowest) {
			local[i].o = xsdk_xsc_to_reg(l, local[i].o);
			if (xsc_failed(l))
				return false;
		}
	}
	XscAlu f = xsdk_xsc_template_mov();
	f.vector_opcode = opcode;
	f.vector_dest = dst;
	f.is_export = export_;
	f.vector_write_mask = mask;
	f.vector_clamp = clamp;
	for (size_t i = 0; i < count; i++) {
		if (!set_src(l, &f, (int)i + 1, local[i].o, local[i].negate, local[i].swizzle))
			return false;
	}
	return xsdk_xsc_emit_alu(l, &f);
}

int64_t xsdk_xsc_emit_copy(
	XscLower *l, XscOperand opnd, int64_t dst, bool export_, bool negate, int64_t swizzle, int64_t mask, bool clamp)
{
	if (dst == XSC_NONE && !export_ && !negate && swizzle == 0 && !clamp && opnd.kind == XSC_OPERAND_REG)
		return opnd.value;
	if (dst == XSC_NONE)
		dst = xsdk_xsc_fresh(l);
	const XscSrc ops[2] = { xsc_src(opnd, negate, swizzle), xsc_src(opnd, negate, swizzle) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAX, ops, 2, dst, export_, mask, clamp) ? dst : XSC_NONE;
}

bool xsdk_xsc_emit_export_constants(XscLower *l, int64_t dst_reg, int64_t zero_mask, int64_t one_mask)
{
	if (!zero_mask && !one_mask)
		return true;
	XscAlu f = xsdk_xsc_template_mov();
	f.vector_opcode = XSC_VECTOR_MAX;
	f.vector_dest = dst_reg;
	f.is_export = true;
	f.vector_write_mask = one_mask;
	f.scalar_write_mask = one_mask;
	f.is_scalar_dest_relative = zero_mask != 0;
	f.vector_clamp = false;
	return xsdk_xsc_emit_alu(l, &f);
}

int64_t xsdk_xsc_emit_scalar(XscLower *l, int64_t sop, int64_t dst, XscOperand src, int64_t src_comp, int64_t mask)
{
	XscAlu f = xsdk_xsc_template_mov();
	f.vector_opcode = XSC_VECTOR_MAX;
	f.vector_dest = 0;
	f.vector_write_mask = 0;
	f.vector_clamp = false;
	f.scalar_opcode = sop;
	f.scalar_dest = dst;
	f.scalar_write_mask = mask;
	f.scalar_clamp = false;
	f.is_export = false;
	// ((src_comp - 3) & 3) << 6 from a table: GCC makes that shift an rldic, which Xenia skips (tools/xenia_scan.py).
	static const uint8_t swizzles[4] = { 0x00, 0x40, 0x80, 0xC0 };
	if (!set_src(l, &f, 3, src, false, swizzles[(src_comp - 3) & 3]))
		return XSC_NONE;
	return xsdk_xsc_emit_alu(l, &f) ? dst : XSC_NONE;
}

XscOperand xsdk_xsc_to_reg(XscLower *l, XscOperand opnd)
{
	if (opnd.kind == XSC_OPERAND_REG)
		return opnd;
	const int64_t r = xsdk_xsc_fresh(l);
	const XscSrc ops[2] = { xsc_src(opnd, false, 0), xsc_src(opnd, false, 0) };
	if (!xsdk_xsc_emit(l, XSC_VECTOR_MAX, ops, 2, r, false, 0xF, false))
		return (XscOperand){ 0 };
	return xsc_reg(r);
}

// The dot product of n components, 1 a scalar in every lane, in all four lanes of dst, or of a fresh register for none.
// What a and b hold past n stays out of it.
int64_t xsdk_xsc_emit_dot(XscLower *l, XscOperand a, XscOperand b, int64_t n, int64_t dst, bool export_)
{
	const int64_t opcode = n == 1 ? XSC_VECTOR_MUL
		: n == 2                  ? XSC_VECTOR_DP2_ADD
		: n == 3                  ? XSC_VECTOR_DP3
								  : XSC_VECTOR_DP4;
	XscSrc ops[3] = { xsc_src(a, false, 0), xsc_src(b, false, 0) };
	size_t count = 2;
	if (n == 2) {
		static const double zero[4] = { 0, 0, 0, 0 };
		const int64_t z = xsdk_xsc_literal_reg(l, zero);
		if (z == XSC_NONE)
			return XSC_NONE;
		ops[count++] = xsc_src(xsc_const(z), false, 0);
	}
	if (dst == XSC_NONE)
		dst = xsdk_xsc_fresh(l);
	return xsdk_xsc_emit(l, opcode, ops, count, dst, export_, 0xF, false) ? dst : XSC_NONE;
}

int64_t xsdk_xsc_recip(XscLower *l, XscOperand opnd, int64_t n)
{
	if (n == 1)
		return xsdk_xsc_emit_scalar(l, XSC_SCALAR_RCP, xsdk_xsc_fresh(l), opnd, 0, 0xF);
	const int64_t r = xsdk_xsc_fresh(l);
	for (int64_t i = 0; i < n; i++) {
		const int64_t ri = xsdk_xsc_emit_scalar(l, XSC_SCALAR_RCP, xsdk_xsc_fresh(l), opnd, i, 0xF);
		if (ri == XSC_NONE)
			return XSC_NONE;
		const XscSrc ops[2] = { xsc_src(xsc_reg(ri), false, 0), xsc_src(xsc_reg(ri), false, 0) };
		if (!xsdk_xsc_emit(l, XSC_VECTOR_MAX, ops, 2, r, false, (int64_t)1 << i, false))
			return XSC_NONE;
	}
	return r;
}

// An int constant's raw literal (lower.py const_val).
static bool const_val(XscLower *l, uint32_t ssa, int64_t *value)
{
	const XscInstr *const c = xsdk_xsc_by_result(l->m, ssa);
	if (!c || c->opcode != SPV_CONSTANT)
		return xsdk_xsc_lower_refuse(l, "%%%u is not an int constant", (unsigned)ssa);
	*value = xsdk_xsc_operand(c, 0);
	return true;
}

// ---- integers as floats (lower.py int_operand) ----

static XscOperand int_arith(XscLower *l, const XscInstr *ins)
{
	const uint32_t op = ins->opcode;
	const uint32_t a = xsdk_xsc_operand(ins, 0);
	const uint32_t b = xsdk_xsc_operand(ins, 1);
	int64_t ca, cb;
	const bool has_a = xsdk_xsc_int_const(l, a, &ca);
	const bool has_b = xsdk_xsc_int_const(l, b, &cb);
	if (op == SPV_I_ADD) {
		if (has_a && ca == 0)
			return xsdk_xsc_int_operand(l, b);
		if (has_b && cb == 0)
			return xsdk_xsc_int_operand(l, a);
	} else if (op == SPV_I_SUB && has_b && cb == 0) {
		return xsdk_xsc_int_operand(l, a);
	} else if (op == SPV_I_MUL) {
		if (has_a && ca == 1)
			return xsdk_xsc_int_operand(l, b);
		if (has_b && cb == 1)
			return xsdk_xsc_int_operand(l, a);
	}
	const XscOperand oa = xsdk_xsc_int_operand(l, a);
	if (xsc_failed(l))
		return oa;
	const XscOperand ob = xsdk_xsc_int_operand(l, b);
	if (xsc_failed(l))
		return ob;
	const int64_t r = xsdk_xsc_fresh(l);
	const XscSrc ops[2] = { xsc_src(oa, false, 0), xsc_src(ob, op == SPV_I_SUB, 0) };
	const int64_t vop = op == SPV_I_MUL ? XSC_VECTOR_MUL : XSC_VECTOR_ADD;
	if (!xsdk_xsc_emit(l, vop, ops, 2, r, false, 0xF, false))
		return (XscOperand){ 0 };
	return xsc_reg(r);
}

// 1/b away from zero, as short of it b * n / b truncates to n - 1.
static double divisor_reciprocal(int64_t b)
{
	const float r = (float)(1.0 / (double)b);
	return fabs((double)r * (double)b) < 1.0 ? nextafterf(r, copysignf(INFINITY, r)) : r;
}

// a / b before it's truncated. rcp lands a hair under some reciprocals (docs/HARDWARE.md, "rcp lands a hair under a
// third and a fifth"), so a is grown by more than that loses and by less than reaches the next whole while |a| is
// under 1.4 million (xenos-toolchain/docs/xsc.md, "Integer division").
static int64_t int_quotient(XscLower *l, uint32_t divisor, XscOperand a, XscOperand b)
{
	int64_t cb;
	const bool known = xsdk_xsc_int_const(l, divisor, &cb) && cb != 0;
	if (xsc_failed(l))
		return XSC_NONE;
	const int64_t k = xsdk_xsc_literal_splat(l, known ? divisor_reciprocal(cb) : 1.0 + 0x1p-21);
	const int64_t scaled = k == XSC_NONE ? XSC_NONE : xsdk_xsc_fresh(l);
	if (scaled == XSC_NONE || !xsc_emit2(l, XSC_VECTOR_MUL, xsc_plain(a), xsc_plain(xsc_const(k)), scaled, false, 0xF))
		return XSC_NONE;
	if (known)
		return scaled;
	const int64_t rb = xsdk_xsc_recip(l, b, 1);
	const int64_t q = rb == XSC_NONE ? XSC_NONE : xsdk_xsc_fresh(l);
	return q != XSC_NONE && xsc_emit2(l, XSC_VECTOR_MUL, xsc_temp(scaled), xsc_temp(rb), q, false, 0xF) ? q : XSC_NONE;
}

static XscOperand int_divide(XscLower *l, const XscInstr *ins)
{
	const uint32_t op = ins->opcode;
	const XscOperand oa = xsdk_xsc_int_operand(l, xsdk_xsc_operand(ins, 0));
	if (xsc_failed(l))
		return oa;
	const XscOperand ob = xsdk_xsc_int_operand(l, xsdk_xsc_operand(ins, 1));
	if (xsc_failed(l))
		return ob;
	const int64_t q = int_quotient(l, xsdk_xsc_operand(ins, 1), oa, ob);
	if (q == XSC_NONE)
		return (XscOperand){ 0 };
	const int64_t t = xsdk_xsc_fresh(l);
	const XscSrc trunc_ops[2] = { xsc_src(xsc_reg(q), false, 0), xsc_src(xsc_reg(q), false, 0) };
	if (!xsdk_xsc_emit(l, XSC_VECTOR_TRUNC, trunc_ops, 2, t, false, 0xF, false))
		return (XscOperand){ 0 };
	if (op == OP_U_DIV || op == SPV_S_DIV)
		return xsc_reg(t);
	// The remainder: a - b * trunc(a / b).
	const int64_t r = xsdk_xsc_fresh(l);
	const XscSrc rem[3] = { xsc_src(ob, true, 0), xsc_src(xsc_reg(t), false, 0), xsc_src(oa, false, 0) };
	if (!xsdk_xsc_emit(l, XSC_VECTOR_MAD, rem, 3, r, false, 0xF, false))
		return (XscOperand){ 0 };
	return xsc_reg(r);
}

// value * scale into a register of its own, floored if floor is.
static int64_t int_scale(XscLower *l, XscOperand value, double scale, bool floor)
{
	const int64_t factor = xsdk_xsc_literal_splat(l, scale);
	const int64_t r = factor == XSC_NONE ? XSC_NONE : xsdk_xsc_fresh(l);
	if (r == XSC_NONE || !xsc_emit2(l, XSC_VECTOR_MUL, xsc_plain(value), xsc_plain(xsc_const(factor)), r, false, 0xF))
		return XSC_NONE;
	if (!floor)
		return r;
	const int64_t f = xsdk_xsc_fresh(l);
	return xsc_emit2(l, XSC_VECTOR_FLOOR, xsc_temp(r), xsc_temp(r), f, false, 0xF) ? f : XSC_NONE;
}

// Two's complement's low n bits of value, 2^n * fract(value * 2^-n), into a register of its own.
static int64_t int_low_bits(XscLower *l, XscOperand value, int n)
{
	const int64_t t = int_scale(l, value, ldexp(1.0, -n), false);
	const int64_t f = t == XSC_NONE ? XSC_NONE : xsdk_xsc_fresh(l);
	if (f == XSC_NONE || !xsc_emit2(l, XSC_VECTOR_FRC, xsc_temp(t), xsc_temp(t), f, false, 0xF))
		return XSC_NONE;
	return int_scale(l, xsc_reg(f), ldexp(1.0, n), false);
}

// A shift by a constant, or an and with a constant run of bits, exact for ints below 2^24, as scaling by a power of two
// is: a << n is a * 2^n, a >> n floor(a * 2^-n), a & ~(2^k - 1) 2^k * floor(a * 2^-k), and a & the bits from k up to
// j a's low j bits less its low k.
static XscOperand int_bits(XscLower *l, const XscInstr *ins)
{
	const uint32_t op = ins->opcode;
	uint32_t a = xsdk_xsc_operand(ins, 0), b = xsdk_xsc_operand(ins, 1);
	int64_t c = 0;
	if (op == OP_BITWISE_AND && xsdk_xsc_int_const(l, a, &c)) {
		a = b;
		b = xsdk_xsc_operand(ins, 0);
	}
	const bool constant = xsdk_xsc_int_const(l, b, &c);
	const uint32_t mask = (uint32_t)c;
	// The mask's run of bits plus its lowest bit is the bit past the run, 0 for a run to bit 31.
	const uint32_t past = mask + (mask & (0u - mask));
	char name[16];
	if (!constant || (op == OP_BITWISE_AND ? (past & (past - 1)) != 0 : (c < 0 || c >= INT_BITS))) {
		xsdk_xsc_lower_refuse(l,
			"%s: Xenos has no bit ops; a shift by a constant from 0 to 31 or an and with a "
			"constant run of bits is lowered, as exact arithmetic on floats",
			xsdk_xsc_op_name(op, name, sizeof name));
		return (XscOperand){ 0 };
	}
	if (op == OP_BITWISE_AND && !mask) {
		const int64_t zero = xsdk_xsc_literal_splat(l, 0.0);
		return zero == XSC_NONE ? (XscOperand){ 0 } : xsc_const(zero);
	}
	const XscOperand value = xsdk_xsc_int_operand(l, a);
	if (xsc_failed(l) || (op == OP_BITWISE_AND ? mask == UINT32_MAX : !c))
		return value;
	int64_t r;
	if (op != OP_BITWISE_AND) {
		const bool left = op == OP_SHIFT_LEFT_LOGICAL;
		r = int_scale(l, value, ldexp(1.0, left ? (int)c : -(int)c), !left);
	} else if (!past) {
		const int k = __builtin_ctz(mask);
		const int64_t f = int_scale(l, value, ldexp(1.0, -k), true);
		r = f == XSC_NONE ? XSC_NONE : int_scale(l, xsc_reg(f), ldexp(1.0, k), false);
	} else {
		const int k = __builtin_ctz(mask);
		r = int_low_bits(l, value, __builtin_ctz(past));
		if (k && r != XSC_NONE) {
			const int64_t high = r, low = int_low_bits(l, value, k);
			r = low == XSC_NONE ? XSC_NONE : xsdk_xsc_fresh(l);
			if (r != XSC_NONE &&
				!xsc_emit2(l, XSC_VECTOR_ADD, xsc_temp(high), xsc_negated(xsc_reg(low)), r, false, 0xF))
				r = XSC_NONE;
		}
	}
	return r == XSC_NONE ? (XscOperand){ 0 } : xsc_reg(r);
}

// xsdk_xsc_block_access for a load, an int's or a bool's from where D3D9 sets it as a float in HLSL's blocks
// (docs/scope/50-hlsl.md). GLSL's uniforms hold its bits, which the shader core has no instruction to turn into a
// number: refused.
static bool load_access(XscLower *l, uint32_t ssa, uint32_t pointer, XscBlockAccess *access, bool *found)
{
	const XscInstr *const chain = xsdk_xsc_by_result(l->m, pointer);
	const bool part = chain && (chain->opcode == SPV_ACCESS_CHAIN || chain->opcode == SPV_IN_BOUNDS_ACCESS_CHAIN);
	const uint32_t base = part ? xsdk_xsc_operand(chain, 0) : pointer;
	const XscRoleKind role = xsdk_xsc_role(l->si, base)->kind;
	const XscType *t = xsdk_xsc_result_type(l, ssa);
	if (t && t->kind == XSC_TYPE_VECTOR)
		t = xsdk_xsc_type(l->m, l->types, t->comp);
	const bool integral = t && (t->kind == XSC_TYPE_INT || t->kind == XSC_TYPE_BOOL);
	if (integral && !xsdk_xsc_hlsl(l->m) && (role == XSC_ROLE_BLOCK || role == XSC_ROLE_CONSTANT))
		return xsdk_xsc_lower_refuse(l,
			"%s: an int, uint or bool uniform, whose bits the shader core can't read as a number; use a float or a vec "
			"(v1)",
			xsdk_xsc_name(l->m, base, "uniform"));
	if (!xsdk_xsc_block_access(l, pointer, access, found))
		return false;
	if (*found && integral)
		xsdk_xsc_integral_place(l, pointer, access);
	return true;
}

// An int Load: a local's value; gl_InstanceIndex or gl_VertexIndex, held as a float in every component
// (xsc_lower_vertex.c); an input's ints, which its fetch makes floats as UBYTE4's are, a scalar, held in x alone, or a
// component spread; or an int or bool in HLSL's blocks, whose registers D3D9 sets as floats (docs/scope/50-hlsl.md).
static XscOperand int_load(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	const uint32_t src = xsdk_xsc_operand(ins, 0);
	const uint32_t limit = l->m->id_limit;
	if (src < limit && l->local_store[src])
		return xsdk_xsc_int_operand(l, l->local_store[src]);
	if (xsdk_xsc_role(l->si, src)->kind == XSC_ROLE_INSTANCE_INDEX)
		return xsc_reg(l->instance);
	if (xsdk_xsc_role(l->si, src)->kind == XSC_ROLE_VERTEX_INDEX)
		return xsc_reg(l->vertex_index);
	if (src < limit && l->inputs[src] != XSC_NONE && result_kind(l, ssa) != XSC_TYPE_INT)
		return xsc_reg(l->inputs[src]);
	const XscInstr *const chain = xsdk_xsc_by_result(l->m, src);
	const bool part = chain && chain->opcode == SPV_ACCESS_CHAIN;
	const uint32_t input = part ? xsdk_xsc_operand(chain, 0) : src;
	int64_t comp = 0;
	if (part && input < limit && l->local_store[input] && xsdk_xsc_int_const(l, xsdk_xsc_operand(chain, 1), &comp)) {
		const XscOperand v = xsdk_xsc_int_operand(l, l->local_store[input]);
		const int64_t r =
			xsc_failed(l) ? XSC_NONE : xsdk_xsc_emit_copy(l, v, XSC_NONE, false, false, xsdk_xsc_bsw(comp), 0xF, false);
		return r == XSC_NONE ? (XscOperand){ 0 } : xsc_reg(r);
	}
	if (input < limit && l->inputs[input] != XSC_NONE &&
		(!part || xsdk_xsc_int_const(l, xsdk_xsc_operand(chain, 1), &comp))) {
		const int64_t r =
			xsdk_xsc_emit_copy(l, xsc_reg(l->inputs[input]), XSC_NONE, false, false, xsdk_xsc_bsw(comp), 0xF, false);
		return r == XSC_NONE ? (XscOperand){ 0 } : xsc_reg(r);
	}
	XscBlockAccess access;
	bool found;
	if (!load_access(l, ssa, src, &access, &found))
		return (XscOperand){ 0 };
	if (found)
		return xsdk_xsc_block_value(l, ssa, &access);
	xsdk_xsc_lower_refuse(l, "integer Load must be a foldable local");
	return (XscOperand){ 0 };
}

static XscOperand int_operand_of(XscLower *l, uint32_t ssa)
{
	int64_t cv;
	const XscInstr *const ins = xsdk_xsc_lower_result(l, ssa);
	if (!ins)
		return (XscOperand){ 0 };
	const uint32_t op = ins->opcode;
	if (xsdk_xsc_int_const(l, ssa, &cv)) {
		const int64_t reg = xsdk_xsc_literal_splat(l, op == SPV_CONSTANT ? xsdk_xsc_scalar_const(l, ssa) : (double)cv);
		return reg == XSC_NONE ? (XscOperand){ 0 } : xsc_const(reg);
	}
	if (op == SPV_LOAD)
		return int_load(l, ssa, ins);
	if (op == SPV_COMPOSITE_EXTRACT) {
		// An int vector's component, spread over a register of its own, as a scalar's is.
		const XscOperand v = xsdk_xsc_int_operand(l, xsdk_xsc_operand(ins, 0));
		const int64_t r = xsc_failed(l)
			? XSC_NONE
			: xsdk_xsc_emit_copy(l, v, XSC_NONE, false, false, xsdk_xsc_bsw(xsdk_xsc_operand(ins, 1)), 0xF, false);
		return r == XSC_NONE ? (XscOperand){ 0 } : xsc_reg(r);
	}
	if (op == SPV_CONVERT_F_TO_S) {
		const XscOperand ov = xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 0));
		if (xsc_failed(l))
			return ov;
		const int64_t r = xsdk_xsc_fresh(l);
		const XscSrc ops[2] = { xsc_src(ov, false, 0), xsc_src(ov, false, 0) };
		if (!xsdk_xsc_emit(l, XSC_VECTOR_TRUNC, ops, 2, r, false, 0xF, false))
			return (XscOperand){ 0 };
		return xsc_reg(r);
	}
	if ((op == SPV_SELECT && xsdk_xsc_is_merge(l, ssa)) || op == XSC_OP_LOOP_PHI || op == XSC_OP_LOOP_RESULT)
		return xsdk_xsc_lower_operand(l, ssa);
	if (op == SPV_I_ADD || op == SPV_I_SUB || op == SPV_I_MUL)
		return int_arith(l, ins);
	if (op == OP_U_DIV || op == SPV_S_DIV || (op >= OP_U_MOD && op <= OP_S_MOD))
		return int_divide(l, ins);
	if (op == OP_SHIFT_RIGHT_ARITHMETIC || op == OP_SHIFT_LEFT_LOGICAL || op == OP_BITWISE_AND)
		return int_bits(l, ins);
	char name[16];
	xsdk_xsc_lower_refuse(
		l, "v1 %s: unsupported integer op %s", xsc_stage_name(l), xsdk_xsc_op_name(op, name, sizeof name));
	return (XscOperand){ 0 };
}

XscOperand xsdk_xsc_int_operand(XscLower *l, uint32_t ssa)
{
	if (!xsdk_xsc_enter(l))
		return (XscOperand){ 0 };
	const XscOperand res = int_operand_of(l, ssa);
	l->depth--;
	return res;
}

// ---- comparisons and booleans as 0.0 and 1.0 ----

// A comparison opcode's set op, and whether its operands swap (lower.py _CMP_VALUE); false for other opcodes.
static bool compare_op(uint32_t opcode, int64_t *xop, bool *swap)
{
	static const struct {
		uint16_t opcode;
		uint8_t xop;
		bool swap;
	} table[] = { { 186, XSC_VECTOR_SGT, false }, { 184, XSC_VECTOR_SGT, true }, { 190, XSC_VECTOR_SGE, false },
		{ 188, XSC_VECTOR_SGE, true }, { 180, XSC_VECTOR_SEQ, false }, { 182, XSC_VECTOR_SNE, false },
		{ 173, XSC_VECTOR_SGT, false }, { 177, XSC_VECTOR_SGT, true }, { 175, XSC_VECTOR_SGE, false },
		{ 179, XSC_VECTOR_SGE, true }, { 172, XSC_VECTOR_SGT, false }, { 176, XSC_VECTOR_SGT, true },
		{ 174, XSC_VECTOR_SGE, false }, { 178, XSC_VECTOR_SGE, true }, { 170, XSC_VECTOR_SEQ, false },
		{ 171, XSC_VECTOR_SNE, false } };
	for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
		if (table[i].opcode == opcode) {
			*xop = table[i].xop;
			*swap = table[i].swap;
			return true;
		}
	}
	return false;
}

static bool compare_value(XscLower *l, const XscInstr *ins, int64_t dst, bool export_)
{
	int64_t xop;
	bool swap;
	if (!compare_op(ins->opcode, &xop, &swap))
		return xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "Op%u isn't a comparison", (unsigned)ins->opcode);
	XscOperand a = xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 0));
	if (xsc_failed(l))
		return false;
	XscOperand b = xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 1));
	if (xsc_failed(l))
		return false;
	if (swap) {
		const XscOperand t = a;
		a = b;
		b = t;
	}
	const XscSrc ops[2] = { xsc_src(a, false, 0), xsc_src(b, false, 0) };
	return xsdk_xsc_emit(l, xop, ops, 2, dst, export_, 0xF, false);
}

XscOperand xsdk_xsc_bool01(XscLower *l, uint32_t ssa)
{
	const XscInstr *const ins = xsdk_xsc_lower_result(l, ssa);
	if (!ins)
		return (XscOperand){ 0 };
	int64_t xop;
	bool swap;
	if (compare_op(ins->opcode, &xop, &swap)) {
		const int64_t r = xsdk_xsc_fresh(l);
		return compare_value(l, ins, r, false) ? xsc_reg(r) : (XscOperand){ 0 };
	}
	return xsdk_xsc_lower_operand(l, ssa);
}

// OpSelect(cond, t, f): cndeq(cond, f, t), as a sum of the arms rounds the smaller away, or cond where they're 1 and 0.
static bool select_value(XscLower *l, const XscInstr *ins, int64_t dst, bool export_)
{
	const XscOperand c = xsdk_xsc_bool01(l, xsdk_xsc_operand(ins, 0));
	if (xsc_failed(l))
		return false;
	double one, zero;
	if (xsdk_xsc_splat_const(l, xsdk_xsc_operand(ins, 1), &one) && is_one(one) &&
		xsdk_xsc_splat_const(l, xsdk_xsc_operand(ins, 2), &zero) && is_zero(zero))
		return xsdk_xsc_emit_copy(l, c, dst, export_, false, 0, 0xF, false) != XSC_NONE;
	const XscOperand t = xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 1));
	if (xsc_failed(l))
		return false;
	const XscOperand f = xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 2));
	if (xsc_failed(l))
		return false;
	return xsc_emit3(l, XSC_VECTOR_CND_EQ, xsc_plain(c), xsc_plain(f), xsc_plain(t), dst, export_, 0xF);
}

// any(bvec) as a horizontal max, all(bvec) a horizontal min (lower.py reduce_bool).
static bool reduce_bool(XscLower *l, const XscInstr *ins, int64_t dst, bool export_, bool is_all)
{
	const uint32_t v = xsdk_xsc_operand(ins, 0);
	const XscOperand vr = xsdk_xsc_to_reg(l, xsdk_xsc_bool01(l, v));
	if (xsc_failed(l))
		return false;
	const int64_t size = xsdk_xsc_vec_size(l, v);
	const int64_t n = size > 1 ? size : 1;
	const int64_t op = is_all ? XSC_VECTOR_MIN : XSC_VECTOR_MAX;
	const int64_t acc = xsdk_xsc_fresh(l);
	const XscSrc first[2] = { xsc_src(vr, false, xsdk_xsc_bsw(0)), xsc_src(vr, false, xsdk_xsc_bsw(0)) };
	if (!xsdk_xsc_emit(l, XSC_VECTOR_MAX, first, 2, acc, false, 0xF, false))
		return false;
	for (int64_t i = 1; i < n; i++) {
		const XscSrc step[2] = { xsc_src(xsc_reg(acc), false, 0), xsc_src(vr, false, xsdk_xsc_bsw(i)) };
		if (!xsdk_xsc_emit(l, op, step, 2, acc, false, 0xF, false))
			return false;
	}
	const XscSrc last[2] = { xsc_src(xsc_reg(acc), false, 0), xsc_src(xsc_reg(acc), false, 0) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAX, last, 2, dst, export_, 0xF, false);
}

static bool logical_not_value(XscLower *l, const XscInstr *ins, int64_t dst, bool export_)
{
	const XscOperand v = xsdk_xsc_bool01(l, xsdk_xsc_operand(ins, 0));
	if (xsc_failed(l))
		return false;
	const int64_t one = xsdk_xsc_literal_splat(l, 1.0);
	if (one == XSC_NONE)
		return false;
	const XscSrc ops[2] = { xsc_src(xsc_const(one), false, 0), xsc_src(v, true, 0) };
	return xsdk_xsc_emit(l, XSC_VECTOR_ADD, ops, 2, dst, export_, 0xF, false);
}

static bool logical_binop_value(XscLower *l, const XscInstr *ins, int64_t dst, bool export_)
{
	const XscOperand a = xsdk_xsc_bool01(l, xsdk_xsc_operand(ins, 0));
	if (xsc_failed(l))
		return false;
	const XscOperand b = xsdk_xsc_bool01(l, xsdk_xsc_operand(ins, 1));
	if (xsc_failed(l))
		return false;
	const int64_t op = ins->opcode == OP_LOGICAL_AND ? XSC_VECTOR_MIN : XSC_VECTOR_MAX;
	const XscSrc ops[2] = { xsc_src(a, false, 0), xsc_src(b, false, 0) };
	return xsdk_xsc_emit(l, op, ops, 2, dst, export_, 0xF, false);
}

// ---- arithmetic (lower.py binop, vts, dot, fdiv, fmod) ----

// A ConstantComposite or CompositeConstruct's parts with zero ones as 0 (lower.py zero_construct_parts); -1 if
// it's neither, or a part is a non-zero constant.
static int zero_construct_parts(XscLower *l, uint32_t ssa, uint32_t *parts, int capacity)
{
	const XscInstr *const ins = xsdk_xsc_by_result(l->m, ssa);
	if (!ins || (ins->opcode != SPV_CONSTANT_COMPOSITE && ins->opcode != SPV_COMPOSITE_CONSTRUCT))
		return -1;
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	if ((int)count > capacity)
		return -1;
	for (uint32_t i = 0; i < count; i++) {
		double v;
		if (!xsdk_xsc_float_const(l, ops[i], &v))
			parts[i] = ops[i];
		else if (is_zero(v))
			parts[i] = 0;
		else
			return -1;
	}
	return (int)count;
}

static int64_t component_swizzle(int64_t comp, int64_t i)
{
	return comp == XSC_BROADCAST ? 0 : ((comp - i) & 3) << (2 * i);
}

// base + a construct whose parts are zero or scalars, lane by lane (lower.py add_zero_construct); XSC_NONE through
// folded false if it doesn't apply.
static int64_t add_zero_construct(XscLower *l, uint32_t base_ssa, uint32_t construct_ssa, int64_t dst, bool export_,
	bool negate_construct, bool clamp, bool *folded)
{
	uint32_t parts[CONST_VECTOR_CAPACITY];
	const int count = zero_construct_parts(l, construct_ssa, parts, CONST_VECTOR_CAPACITY);
	*folded = count >= 0;
	if (!*folded)
		return XSC_NONE;
	const XscOperand base = xsdk_xsc_lower_operand(l, base_ssa);
	if (xsc_failed(l))
		return XSC_NONE;
	int64_t zero_mask = 0;
	bool all_zero = true;
	for (int i = 0; i < count; i++) {
		if (!parts[i])
			zero_mask |= (int64_t)1 << i;
		else
			all_zero = false;
	}
	if (dst == XSC_NONE) {
		if (all_zero)
			return xsdk_xsc_emit_copy(l, base, XSC_NONE, export_, false, 0, 0xF, clamp);
		dst = xsdk_xsc_fresh(l);
	}
	if (zero_mask && xsdk_xsc_emit_copy(l, base, dst, export_, false, 0, zero_mask, clamp) == XSC_NONE)
		return XSC_NONE;
	for (int i = 0; i < count; i++) {
		if (!parts[i])
			continue;
		const XscOrigin origin = xsdk_xsc_scalar_origin(l, parts[i]);
		if (xsc_failed(l))
			return XSC_NONE;
		const XscSrc ops[2] = { xsc_src(base, false, 0),
			xsc_src(origin.o, negate_construct, component_swizzle(origin.comp, i)) };
		if (!xsdk_xsc_emit(l, XSC_VECTOR_ADD, ops, 2, dst, export_, (int64_t)1 << i, clamp))
			return XSC_NONE;
	}
	return dst;
}

static int64_t copy_of(XscLower *l, uint32_t ssa, int64_t dst, bool export_, bool negate, bool clamp)
{
	const XscOperand o = xsdk_xsc_lower_operand(l, ssa);
	if (xsc_failed(l))
		return XSC_NONE;
	return xsdk_xsc_emit_copy(l, o, dst, export_, negate, 0, 0xF, clamp);
}

int64_t xsdk_xsc_binop(XscLower *l, uint32_t op, uint32_t a, uint32_t b, int64_t dst, bool export_, bool clamp)
{
	double ca, cb;
	const bool has_a = xsdk_xsc_float_const01(l, a, &ca);
	const bool has_b = xsdk_xsc_float_const01(l, b, &cb);
	bool folded;
	int64_t r;
	if (op == SPV_F_ADD) {
		if (has_a && ca == 0.0)
			return copy_of(l, b, dst, export_, false, clamp);
		if (has_b && cb == 0.0)
			return copy_of(l, a, dst, export_, false, clamp);
		r = add_zero_construct(l, a, b, dst, export_, false, clamp, &folded);
		if (folded || xsc_failed(l))
			return r;
		r = add_zero_construct(l, b, a, dst, export_, false, clamp, &folded);
		if (folded || xsc_failed(l))
			return r;
	} else if (op == SPV_F_SUB) {
		if (has_b && cb == 0.0)
			return copy_of(l, a, dst, export_, false, clamp);
		if (has_a && ca == 0.0)
			return copy_of(l, b, dst, export_, true, clamp);
		r = add_zero_construct(l, a, b, dst, export_, true, clamp, &folded);
		if (folded || xsc_failed(l))
			return r;
	} else if (op == SPV_F_MUL) {
		if (has_a && ca == 1.0)
			return copy_of(l, b, dst, export_, false, clamp);
		if (has_b && cb == 1.0)
			return copy_of(l, a, dst, export_, false, clamp);
	}
	const XscOperand oa = xsdk_xsc_lower_operand(l, a);
	if (xsc_failed(l))
		return XSC_NONE;
	const XscOperand ob = xsdk_xsc_lower_operand(l, b);
	if (xsc_failed(l))
		return XSC_NONE;
	if (dst == XSC_NONE)
		dst = xsdk_xsc_fresh(l);
	const XscSrc ops[2] = { xsc_src(oa, false, 0), xsc_src(ob, op == SPV_F_SUB, 0) };
	const int64_t vop = op == SPV_F_MUL ? XSC_VECTOR_MUL : XSC_VECTOR_ADD;
	return xsdk_xsc_emit(l, vop, ops, 2, dst, export_, 0xF, clamp) ? dst : XSC_NONE;
}

int64_t xsdk_xsc_emit_clamped(XscLower *l, uint32_t ssa, int64_t dst, bool export_)
{
	const XscInstr *const vi = xsdk_xsc_lower_result(l, ssa);
	if (!vi)
		return XSC_NONE;
	if (vi->opcode == SPV_F_ADD || vi->opcode == SPV_F_SUB || vi->opcode == SPV_F_MUL)
		return xsdk_xsc_binop(l, vi->opcode, xsdk_xsc_operand(vi, 0), xsdk_xsc_operand(vi, 1), dst, export_, true);
	const XscOperand r = xsdk_xsc_lower_operand(l, ssa);
	if (xsc_failed(l))
		return XSC_NONE;
	const XscSrc ops[2] = { xsc_src(r, false, 0), xsc_src(r, false, 0) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAX, ops, 2, dst, export_, 0xF, true) ? dst : XSC_NONE;
}

static int64_t vts(XscLower *l, uint32_t vec, uint32_t scal, int64_t dst, bool export_)
{
	double one;
	if (xsdk_xsc_float_const01(l, scal, &one) && one == 1.0)
		return copy_of(l, vec, dst, export_, false, false);
	const XscOperand ov = xsdk_xsc_lower_operand(l, vec);
	if (xsc_failed(l))
		return XSC_NONE;
	const XscOperand os = xsdk_xsc_lower_operand(l, scal);
	if (xsc_failed(l))
		return XSC_NONE;
	if (dst == XSC_NONE)
		dst = xsdk_xsc_fresh(l);
	const XscSrc ops[2] = { xsc_src(ov, false, 0), xsc_src(os, false, xsdk_xsc_bsw(0)) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MUL, ops, 2, dst, export_, 0xF, false) ? dst : XSC_NONE;
}

static int64_t dot(XscLower *l, uint32_t a, uint32_t b, int64_t dst, bool export_)
{
	const int64_t axis_b = axis_component(l, b);
	if (axis_b >= 0) {
		const XscOperand oa = xsdk_xsc_lower_operand(l, a);
		if (xsc_failed(l))
			return XSC_NONE;
		return xsdk_xsc_emit_copy(l, oa, dst, export_, false, xsdk_xsc_bsw(axis_b), 0xF, false);
	}
	const int64_t axis_a = axis_component(l, a);
	if (axis_a >= 0) {
		const XscOperand ob = xsdk_xsc_lower_operand(l, b);
		if (xsc_failed(l))
			return XSC_NONE;
		return xsdk_xsc_emit_copy(l, ob, dst, export_, false, xsdk_xsc_bsw(axis_a), 0xF, false);
	}
	const XscOperand oa = xsdk_xsc_lower_operand(l, a);
	if (xsc_failed(l))
		return XSC_NONE;
	const XscOperand ob = xsdk_xsc_lower_operand(l, b);
	if (xsc_failed(l))
		return XSC_NONE;
	return xsdk_xsc_emit_dot(l, oa, ob, xsdk_xsc_vec_size(l, a), dst, export_);
}

// Whether b is a construct of one non-constant scalar (lower.py fdiv's scalar_b).
static bool scalar_construct(XscLower *l, uint32_t b)
{
	const XscInstr *const bi = xsdk_xsc_by_result(l->m, b);
	if (!bi || bi->opcode != SPV_COMPOSITE_CONSTRUCT)
		return false;
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(bi, &count);
	bool same = count > 0;
	for (uint32_t i = 1; i < count; i++)
		same = same && ops[i] == ops[0];
	if (!same)
		return false;
	const XscInstr *const part = xsdk_xsc_lower_result(l, ops[0]);
	return part && part->opcode != SPV_CONSTANT;
}

// A constant divisor's reciprocals, a lane each the float nearest 1 / c, which the GPU's rcp is no nearer to
// (docs/HARDWARE.md, "rcp lands a hair under a third and a fifth"); false unless every lane and its reciprocal are
// normal floats, so a 0, an infinity, a NaN or a denormal keeps the GPU's rcp.
static bool constant_reciprocals(XscLower *l, uint32_t b, double recip[4])
{
	double vals[CONST_VECTOR_CAPACITY];
	int count = const_vector(l, b, vals, CONST_VECTOR_CAPACITY);
	if (count < 0 && xsdk_xsc_vec_size(l, b) == 1 && xsdk_xsc_float_const(l, b, vals))
		count = 1;
	if (count < 1 || count > 4)
		return false;
	for (int i = 0; i < 4; i++) {
		const float c = (float)vals[i < count ? i : count - 1];
		const float r = (float)(1.0 / c);
		if (!isnormal(c) || !isnormal(r))
			return false;
		recip[i] = r;
	}
	return true;
}

static int64_t fdiv(XscLower *l, uint32_t a, uint32_t b, int64_t dst, bool export_)
{
	double one;
	if (xsdk_xsc_float_const01(l, b, &one) && one == 1.0)
		return copy_of(l, a, dst, export_, false, false);
	double recip[4];
	if (constant_reciprocals(l, b, recip)) {
		const XscOperand oa = xsdk_xsc_lower_operand(l, a);
		const int64_t rb = xsc_failed(l) ? XSC_NONE : xsdk_xsc_literal_reg(l, recip);
		if (rb == XSC_NONE)
			return XSC_NONE;
		if (dst == XSC_NONE)
			dst = xsdk_xsc_fresh(l);
		const XscSrc ops[2] = { xsc_src(oa, false, 0), xsc_src(xsc_const(rb), false, 0) };
		return xsdk_xsc_emit(l, XSC_VECTOR_MUL, ops, 2, dst, export_, 0xF, false) ? dst : XSC_NONE;
	}
	const XscOperand oa = xsdk_xsc_lower_operand(l, a);
	if (xsc_failed(l))
		return XSC_NONE;
	const XscOperand ob = xsdk_xsc_lower_operand(l, b);
	if (xsc_failed(l))
		return XSC_NONE;
	const bool scalar_b = scalar_construct(l, b);
	if (xsc_failed(l))
		return XSC_NONE;
	if (dst == XSC_NONE)
		dst = xsdk_xsc_fresh(l);
	const int64_t size_a = xsdk_xsc_vec_size(l, a);
	const int64_t size_b = xsdk_xsc_vec_size(l, b);
	int64_t n = size_a > size_b ? size_a : size_b;
	n = n > 1 ? n : 1;
	if (scalar_b || n == 1) {
		const int64_t rb = xsdk_xsc_emit_scalar(l, XSC_SCALAR_RCP, xsdk_xsc_fresh(l), ob, 0, 0xF);
		if (rb == XSC_NONE)
			return XSC_NONE;
		const XscSrc ops[2] = { xsc_src(oa, false, 0), xsc_src(xsc_reg(rb), false, 0) };
		return xsdk_xsc_emit(l, XSC_VECTOR_MUL, ops, 2, dst, export_, 0xF, false) ? dst : XSC_NONE;
	}
	for (int64_t i = 0; i < n; i++) {
		const int64_t rb = xsdk_xsc_emit_scalar(l, XSC_SCALAR_RCP, xsdk_xsc_fresh(l), ob, i, 0xF);
		if (rb == XSC_NONE)
			return XSC_NONE;
		const XscSrc ops[2] = { xsc_src(oa, false, 0), xsc_src(xsc_reg(rb), false, 0) };
		if (!xsdk_xsc_emit(l, XSC_VECTOR_MUL, ops, 2, dst, export_, (int64_t)1 << i, false))
			return XSC_NONE;
	}
	return dst;
}

static int64_t fmod_value(XscLower *l, uint32_t a, uint32_t b, int64_t dst, bool export_)
{
	XscOperand oa = xsdk_xsc_lower_operand(l, a);
	if (xsc_failed(l))
		return XSC_NONE;
	const XscOperand ob = xsdk_xsc_lower_operand(l, b);
	if (xsc_failed(l))
		return XSC_NONE;
	const int64_t q = fdiv(l, a, b, XSC_NONE, false);
	if (q == XSC_NONE)
		return XSC_NONE;
	const int64_t fq = xsdk_xsc_fresh(l);
	const XscSrc floor_ops[2] = { xsc_src(xsc_reg(q), false, 0), xsc_src(xsc_reg(q), false, 0) };
	if (!xsdk_xsc_emit(l, XSC_VECTOR_FLOOR, floor_ops, 2, fq, false, 0xF, false))
		return XSC_NONE;
	if (dst == XSC_NONE)
		dst = xsdk_xsc_fresh(l);
	if (oa.kind == XSC_OPERAND_CONST && ob.kind == XSC_OPERAND_CONST) {
		oa = xsdk_xsc_to_reg(l, oa);
		if (xsc_failed(l))
			return XSC_NONE;
	}
	const XscSrc ops[3] = { xsc_src(ob, true, 0), xsc_src(xsc_reg(fq), false, 0), xsc_src(oa, false, 0) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAD, ops, 3, dst, export_, 0xF, false) ? dst : XSC_NONE;
}

// ---- operands (lower.py operand, scalar_origin) ----

// A scalar as a value of its own: its component, wherever it is, in every component of a fresh register, by a max of
// it with itself.
static XscOperand scalar_value(XscLower *l, uint32_t ssa)
{
	const XscOrigin origin = xsdk_xsc_scalar_origin(l, ssa);
	if (xsc_failed(l))
		return (XscOperand){ 0 };
	const int64_t swizzle = origin.comp == XSC_BROADCAST ? 0 : xsdk_xsc_bsw(origin.comp);
	const int64_t r = xsdk_xsc_fresh(l);
	const XscSrc ops[2] = { xsc_src(origin.o, false, swizzle), xsc_src(origin.o, false, swizzle) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAX, ops, 2, r, false, 0xF, false) ? xsc_reg(r) : (XscOperand){ 0 };
}

// The constant array a chain indexes: its base the array, as the unroller leaves a local array at a run-time index, or
// a local stored with it once; 0 for any other, refused for another local array at a run-time index.
static uint32_t constant_array(XscLower *l, const XscInstr *chain)
{
	if (!chain || chain->opcode != SPV_ACCESS_CHAIN || xsdk_xsc_operand_count(chain) != 2)
		return 0;
	uint32_t base = xsdk_xsc_operand(chain, 0);
	if (base < l->m->id_limit && l->local_store[base])
		base = l->local_store[base];
	const XscInstr *const made = xsdk_xsc_by_result(l->m, base);
	const XscType *t = made ? xsdk_xsc_type(l->m, l->types, made->result_type) : NULL;
	if (t && t->kind == XSC_TYPE_POINTER)
		t = xsdk_xsc_type(l->m, l->types, t->comp);
	if (!t || t->kind != XSC_TYPE_ARRAY || xsdk_xsc_role(l->si, base)->kind != XSC_ROLE_NONE)
		return 0;
	if (made->opcode == SPV_CONSTANT_COMPOSITE)
		return base;
	int64_t index;
	if (!xsdk_xsc_int_const(l, xsdk_xsc_operand(chain, 1), &index))
		xsdk_xsc_lower_refuse(l, "a run-time index into a local array other than a constant one (v1)");
	return 0;
}

static XscOperand load_operand(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	const uint32_t src = xsdk_xsc_operand(ins, 0);
	const XscInstr *const ptr = xsdk_xsc_by_result(l->m, src);
	const uint32_t array = constant_array(l, ptr);
	if (array || xsc_failed(l))
		return array ? xsdk_xsc_constant_element(l, array, xsdk_xsc_operand(ptr, 1)) : (XscOperand){ 0 };
	XscBlockAccess access;
	bool found;
	if (!load_access(l, ssa, src, &access, &found))
		return (XscOperand){ 0 };
	if (found)
		return xsdk_xsc_block_value(l, ssa, &access);
	if (ptr && ptr->opcode == SPV_ACCESS_CHAIN)
		return scalar_value(l, ssa);
	const bool known = src < l->m->id_limit;
	// A scalar interpolant or vertex input holds its value in x alone, so it's spread over a register of its own.
	const XscTypeKind kind = result_kind(l, ssa);
	if (known && l->inputs[src] != XSC_NONE && (kind == XSC_TYPE_FLOAT || kind == XSC_TYPE_BOOL))
		return scalar_value(l, ssa);
	if (known && l->inputs[src] != XSC_NONE)
		return xsc_reg(l->inputs[src]);
	if (known && l->local_values[src].kind != XSC_OPERAND_NONE)
		return l->local_values[src];
	if (known && l->local_store[src])
		return xsdk_xsc_lower_operand(l, l->local_store[src]);
	const XscRole *const role = xsdk_xsc_role(l->si, src);
	if (role->kind == XSC_ROLE_CONSTANT) {
		if (role->b > 1) {
			const XscMatrix *const mat = xsdk_xsc_matrix_operands(l, ssa);
			return mat ? (XscOperand){ XSC_OPERAND_MAT, 0, mat } : (XscOperand){ 0 };
		}
		return xsc_const(role->a);
	}
	if (role->kind == XSC_ROLE_INSTANCE_INDEX)
		return xsc_reg(l->instance);
	if (role->kind == XSC_ROLE_VERTEX_INDEX)
		return xsc_reg(l->vertex_index);
	xsdk_xsc_lower_refuse(l, "%s: unresolved Load %%%u", xsc_stage_name(l), (unsigned)src);
	return (XscOperand){ 0 };
}

static XscOperand composite_insert(XscLower *l, const XscInstr *ins)
{
	const XscOperand base = xsdk_xsc_to_reg(l, xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 1)));
	if (xsc_failed(l))
		return base;
	const int64_t r = xsdk_xsc_fresh(l);
	const XscSrc copy[2] = { xsc_src(base, false, 0), xsc_src(base, false, 0) };
	if (!xsdk_xsc_emit(l, XSC_VECTOR_MAX, copy, 2, r, false, 0xF, false))
		return (XscOperand){ 0 };
	const int64_t idx = xsdk_xsc_operand(ins, 2);
	if (idx > 3) {
		xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "component %lld", (long long)idx);
		return (XscOperand){ 0 };
	}
	const XscOrigin origin = xsdk_xsc_scalar_origin(l, xsdk_xsc_operand(ins, 0));
	if (xsc_failed(l))
		return (XscOperand){ 0 };
	const int64_t swizzle = component_swizzle(origin.comp, idx);
	const XscSrc ops[2] = { xsc_src(origin.o, false, swizzle), xsc_src(origin.o, false, swizzle) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAX, ops, 2, r, false, (int64_t)1 << idx, false) ? xsc_reg(r)
																						: (XscOperand){ 0 };
}

// A shuffle reading the second vector (SPIR-V 1.0, section 3.32.12, OpVectorShuffle), as spirv-opt folds a select on
// a constant bool vector to: a masked copy of each lane from its source; an undefined lane is left.
static XscOperand two_source_shuffle(XscLower *l, const uint32_t *ops, uint32_t n, uint32_t first_size)
{
	const XscOperand sources[2] = { xsdk_xsc_lower_operand(l, ops[0]), xsdk_xsc_lower_operand(l, ops[1]) };
	if (xsc_failed(l))
		return (XscOperand){ 0 };
	const int64_t r = xsdk_xsc_fresh(l);
	for (uint32_t i = 0; i < n; i++) {
		const uint32_t k = ops[2 + i];
		if (k == UNDEFINED_COMPONENT)
			continue;
		const bool second = k >= first_size;
		const XscSrc s = xsc_src(sources[second], false, component_swizzle(second ? k - first_size : k, i));
		if (!xsc_emit2(l, XSC_VECTOR_MAX, s, s, r, false, (int64_t)1 << i))
			return (XscOperand){ 0 };
	}
	return xsc_reg(r);
}

static XscOperand vector_shuffle(XscLower *l, const XscInstr *ins)
{
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	const uint32_t n = count > 2 ? count - 2 : 0;
	const uint32_t first_size = (uint32_t)xsdk_xsc_vec_size(l, ops[0]);
	bool identity = n <= first_size;
	bool first_source = true;
	for (uint32_t i = 0; i < n; i++) {
		identity = identity && ops[2 + i] == i;
		first_source = first_source && ops[2 + i] < first_size;
	}
	if (identity)
		return xsdk_xsc_lower_operand(l, ops[0]);
	if (!first_source && n <= 4)
		return two_source_shuffle(l, ops, n, first_size);
	if (n > 4) {
		char text[TEXT_BYTES];
		size_t length = (size_t)snprintf(text, sizeof text, "[");
		for (uint32_t i = 0; i < n && length < sizeof text; i++)
			length += (size_t)snprintf(text + length, sizeof text - length, "%s%u", i ? ", " : "", ops[2 + i]);
		xsdk_xsc_lower_refuse(l, "two-source swizzle %s] (v1)", text);
		return (XscOperand){ 0 };
	}
	const XscOperand base = xsdk_xsc_lower_operand(l, ops[0]);
	if (xsc_failed(l))
		return base;
	int64_t idxs[4];
	for (uint32_t i = 0; i < n; i++)
		idxs[i] = ops[2 + i];
	const int64_t swizzle = xsdk_xsc_swz(idxs, n);
	const int64_t r = xsdk_xsc_fresh(l);
	const XscSrc src[2] = { xsc_src(base, false, swizzle), xsc_src(base, false, swizzle) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAX, src, 2, r, false, 0xF, false) ? xsc_reg(r) : (XscOperand){ 0 };
}

static XscOperand constant_operand(XscLower *l, const XscInstr *ins, uint32_t ssa)
{
	double values[4] = { 0, 0, 0, 0 };
	if (ins->opcode == SPV_CONSTANT) {
		const double v = xsdk_xsc_scalar_const(l, ssa);
		values[0] = values[1] = values[2] = values[3] = v;
	} else {
		uint32_t count;
		const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
		for (uint32_t i = 0; i < count; i++) {
			const XscInstr *const lane = xsdk_xsc_by_result(l->m, ops[i]);
			// A bool vector's lanes 1.0 and 0.0, as the lowering holds bools.
			const uint32_t op = lane ? lane->opcode : 0;
			const double v = op == SPV_CONSTANT_TRUE ? 1.0
				: op == SPV_CONSTANT_FALSE           ? 0.0
													 : xsdk_xsc_scalar_const(l, ops[i]);
			if (xsc_failed(l))
				return (XscOperand){ 0 };
			if (i < 4)
				values[i] = v;
		}
	}
	const int64_t reg = xsdk_xsc_literal_reg(l, values);
	return reg == XSC_NONE ? (XscOperand){ 0 } : xsc_const(reg);
}

static XscOperand construct_value(XscLower *l, const XscInstr *ins, int64_t r);

static XscOperand construct_operand(XscLower *l, const XscInstr *ins)
{
	uint32_t count;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &count);
	bool same = count > 0;
	for (uint32_t i = 1; i < count; i++)
		same = same && ops[i] == ops[0];
	if (same) {
		const XscInstr *const part = xsdk_xsc_lower_result(l, ops[0]);
		if (!part)
			return (XscOperand){ 0 };
		if (part->opcode != SPV_CONSTANT)
			return xsdk_xsc_lower_operand(l, ops[0]);
		const int64_t reg = xsdk_xsc_literal_splat(l, xsdk_xsc_scalar_const(l, ops[0]));
		return reg == XSC_NONE ? (XscOperand){ 0 } : xsc_const(reg);
	}
	return construct_value(l, ins, xsdk_xsc_fresh(l));
}

static XscOperand from_reg(int64_t reg)
{
	return reg == XSC_NONE ? (XscOperand){ 0 } : xsc_reg(reg);
}

static XscOperand matrix_operand(XscLower *l, uint32_t ssa)
{
	const XscMatrix *const mat = xsdk_xsc_matrix_operands(l, ssa);
	return mat ? (XscOperand){ XSC_OPERAND_MAT, 0, mat } : (XscOperand){ 0 };
}

// The value ops operand() resolves through the arithmetic it emits.
static XscOperand value_operand(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	const uint32_t op = ins->opcode;
	const uint32_t a = xsdk_xsc_operand(ins, 0);
	const uint32_t b = xsdk_xsc_operand(ins, 1);
	switch (op) {
	case SPV_MATRIX_TIMES_VECTOR:
		return from_reg(xsdk_xsc_emit_mat_vec(l, a, b, XSC_NONE, false));
	case SPV_VECTOR_TIMES_MATRIX:
		return from_reg(xsdk_xsc_emit_vec_mat(l, a, b, XSC_NONE, false));
	case SPV_MATRIX_TIMES_MATRIX:
	case SPV_MATRIX_TIMES_SCALAR:
	case SPV_TRANSPOSE:
		return matrix_operand(l, ssa);
	case SPV_F_ADD:
	case SPV_F_SUB:
	case SPV_F_MUL:
		return from_reg(xsdk_xsc_binop(l, op, a, b, XSC_NONE, false, false));
	case SPV_F_NEGATE: {
		// A source's negate modifier on a copy, a scalar's spread over the register, as scalar_value does.
		if (result_kind(l, ssa) != XSC_TYPE_FLOAT)
			return from_reg(copy_of(l, a, XSC_NONE, false, true, false));
		const XscOrigin o = xsdk_xsc_scalar_origin(l, a);
		const int64_t swizzle = o.comp == XSC_BROADCAST ? 0 : xsdk_xsc_bsw(o.comp);
		return xsc_failed(l) ? (XscOperand){ 0 }
							 : from_reg(xsdk_xsc_emit_copy(l, o.o, XSC_NONE, false, true, swizzle, 0xF, false));
	}
	case SPV_VECTOR_TIMES_SCALAR:
		return from_reg(vts(l, a, b, XSC_NONE, false));
	case SPV_DOT:
		return from_reg(dot(l, a, b, XSC_NONE, false));
	case SPV_F_DIV:
		return from_reg(fdiv(l, a, b, XSC_NONE, false));
	case SPV_F_MOD:
		return from_reg(fmod_value(l, a, b, XSC_NONE, false));
	case SPV_CONSTANT:
	case SPV_CONSTANT_COMPOSITE:
		return constant_operand(l, ins, ssa);
	case SPV_UNDEF: {
		// A component the shader reads and never stored: any value, 0 here.
		const int64_t zero = xsdk_xsc_literal_splat(l, 0);
		return zero == XSC_NONE ? (XscOperand){ 0 } : xsc_const(zero);
	}
	case SPV_COMPOSITE_CONSTRUCT:
		return construct_operand(l, ins);
	case SPV_EXT_INST:
		if (b == GLSL_MATRIX_INVERSE)
			return matrix_operand(l, ssa);
		return from_reg(xsdk_xsc_extinst(l, ins, XSC_NONE, false));
	case SPV_CONVERT_S_TO_F:
		return xsdk_xsc_int_operand(l, a);
	case SPV_COMPOSITE_EXTRACT:
		// A float out of a vector that's a value rather than a variable, as glslang makes of `vec3(x).r`: its
		// component, as a scalar loaded from a block is. Anything else extracted stays refused below.
		if (result_kind(l, ssa) == XSC_TYPE_FLOAT)
			return scalar_value(l, ssa);
		// A matrix value's column, as glslang adds matrices a column at a time.
		if (xsdk_xsc_operand_count(ins) == 2 && xsdk_xsc_result_type(l, a) &&
			xsdk_xsc_result_type(l, a)->kind == XSC_TYPE_MATRIX)
			return xsdk_xsc_matrix_column(l, a, b);
		break;
	default:
		break;
	}
	char name[16];
	if (op >= OP_SHIFT_RIGHT_LOGICAL && op <= OP_NOT)
		xsdk_xsc_lower_refuse(l,
			"%s: bitwise/shift operators have no Xenos float-ALU equivalent (the GPU has no bit ops); restructure "
			"with arithmetic, or precompute on the host",
			xsdk_xsc_op_name(op, name, sizeof name));
	else
		xsdk_xsc_lower_refuse(l, "v1 %s: unhandled op %s", xsc_stage_name(l), xsdk_xsc_op_name(op, name, sizeof name));
	return (XscOperand){ 0 };
}

// A comparison or boolean op's value, 1.0 where it holds and 0.0 elsewhere.
static XscOperand boolean_operand(XscLower *l, const XscInstr *ins)
{
	const uint32_t op = ins->opcode;
	int64_t xop;
	bool swap;
	const int64_t r = xsdk_xsc_fresh(l);
	bool ok;
	if (compare_op(op, &xop, &swap))
		ok = compare_value(l, ins, r, false);
	else if (op == SPV_SELECT)
		ok = select_value(l, ins, r, false);
	else if (op == OP_ANY || op == OP_ALL)
		ok = reduce_bool(l, ins, r, false, op == OP_ALL);
	else if (op == OP_LOGICAL_NOT)
		ok = logical_not_value(l, ins, r, false);
	else
		ok = logical_binop_value(l, ins, r, false);
	return ok ? xsc_reg(r) : (XscOperand){ 0 };
}

static bool boolean_op(uint32_t op)
{
	int64_t xop;
	bool swap;
	return compare_op(op, &xop, &swap) || op == SPV_SELECT || op == OP_ANY || op == OP_ALL || op == OP_LOGICAL_NOT ||
		op == OP_LOGICAL_OR || op == OP_LOGICAL_AND;
}

static XscOperand regs_by_id(XscLower *l, const int64_t *regs, uint32_t ssa, const char *message)
{
	if (ssa >= l->m->id_limit || regs[ssa] == XSC_NONE) {
		xsdk_xsc_lower_refuse(l, "%s", message);
		return (XscOperand){ 0 };
	}
	return xsc_reg(regs[ssa]);
}

// A depth comparison's sample, a float in every component (xsc_lower_fragment.c, compare_depth).
static bool is_comparison(uint32_t op)
{
	return op == SPV_IMAGE_SAMPLE_DREF_IMPLICIT_LOD || op == SPV_IMAGE_SAMPLE_DREF_EXPLICIT_LOD;
}

static XscOperand operand_of(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	const uint32_t op = ins->opcode;
	if (op == SPV_SELECT && xsdk_xsc_is_merge(l, ssa))
		return xsdk_xsc_merge_operand(l, ssa);
	if (op == XSC_OP_LOOP_RESULT)
		return xsdk_xsc_loop_operand(l, ssa);
	if (op == XSC_OP_LOOP_PHI) {
		// Within the loop's body the value is its register, cached, and a sample or derivative of it is lowered there.
		xsdk_xsc_lower_refuse(l, "a hardware loop's value read outside its pass (v1)");
		return (XscOperand){ 0 };
	}
	if (op == SPV_CONSTANT_TRUE || op == SPV_CONSTANT_FALSE) {
		const int64_t reg = xsdk_xsc_literal_splat(l, op == SPV_CONSTANT_TRUE ? 1.0 : 0.0);
		return reg == XSC_NONE ? (XscOperand){ 0 } : xsc_const(reg);
	}
	if (boolean_op(op))
		return boolean_operand(l, ins);
	const XscTypeKind kind = result_kind(l, ssa);
	if (kind == XSC_TYPE_INT)
		return xsdk_xsc_int_operand(l, ssa);
	double v;
	if (kind == XSC_TYPE_FLOAT && xsdk_xsc_float_const(l, ssa, &v)) {
		const int64_t reg = xsdk_xsc_literal_splat(l, v);
		return reg == XSC_NONE ? (XscOperand){ 0 } : xsc_const(reg);
	}
	if (op == SPV_LOAD)
		return load_operand(l, ssa, ins);
	// A sample or derivative of what a hardware loop's pass works out is lowered here, in the pass, after its inputs.
	const bool now = xsc_in_pass(l, ssa);
	if (op == SPV_IMAGE_SAMPLE_IMPLICIT_LOD || op == SPV_IMAGE_SAMPLE_EXPLICIT_LOD || is_comparison(op) ||
		op == SPV_IMAGE_SAMPLE_PROJ_IMPLICIT_LOD || op == SPV_IMAGE_SAMPLE_PROJ_EXPLICIT_LOD) {
		int64_t slot;
		if (now && l->sample_reg[ssa] == XSC_NONE && !xsdk_xsc_emit_sample(l, ssa, ins, &slot))
			return (XscOperand){ 0 };
		return regs_by_id(l, l->sample_reg, ssa, "ImageSample was not gathered before lowering");
	}
	if (op == SPV_COMPOSITE_INSERT)
		return composite_insert(l, ins);
	if (op == SPV_VECTOR_SHUFFLE)
		return vector_shuffle(l, ins);
	if (op >= SPV_DPDX && op <= SPV_FWIDTH) {
		if (now && l->deriv_reg[ssa] == XSC_NONE && !xsdk_xsc_emit_derivative(l, ssa, ins))
			return (XscOperand){ 0 };
		return regs_by_id(l, l->deriv_reg, ssa, "derivative was not gathered before lowering");
	}
	return value_operand(l, ssa, ins);
}

XscOperand xsdk_xsc_lower_operand(XscLower *l, uint32_t ssa)
{
	if (ssa < l->m->id_limit && l->op_cache[ssa].kind != XSC_OPERAND_NONE)
		return l->op_cache[ssa];
	const XscInstr *const ins = xsdk_xsc_lower_result(l, ssa);
	if (!ins)
		return (XscOperand){ 0 };
	if (!xsdk_xsc_enter(l))
		return (XscOperand){ 0 };
	const XscOperand res = operand_of(l, ssa, ins);
	l->depth--;
	if (!xsc_failed(l))
		l->op_cache[ssa] = res;
	return res;
}

static XscOrigin origin(XscOperand o, int64_t comp)
{
	return (XscOrigin){ o, comp };
}

static XscOrigin load_origin(XscLower *l, uint32_t ssa, const XscInstr *ins, bool *resolved)
{
	*resolved = true;
	const uint32_t src = xsdk_xsc_operand(ins, 0);
	const XscInstr *const ptr = xsdk_xsc_by_result(l->m, src);
	const uint32_t array = constant_array(l, ptr);
	if (array || xsc_failed(l))
		return origin(
			array ? xsdk_xsc_constant_element(l, array, xsdk_xsc_operand(ptr, 1)) : (XscOperand){ 0 }, XSC_BROADCAST);
	XscBlockAccess access;
	bool found;
	if (!load_access(l, ssa, src, &access, &found))
		return origin((XscOperand){ 0 }, 0);
	if (found) {
		const XscType *const t = xsdk_xsc_type(l->m, l->types, access.tid);
		if (!t) {
			xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "type %%%u: not one xost reads", (unsigned)access.tid);
			return origin((XscOperand){ 0 }, 0);
		}
		if (t->kind != XSC_TYPE_VECTOR)
			return origin(xsdk_xsc_block_register(l, &access, 0), access.comp);
		return origin(xsdk_xsc_block_value(l, ssa, &access), XSC_BROADCAST);
	}
	const uint32_t limit = l->m->id_limit;
	if (ptr && ptr->opcode == SPV_ACCESS_CHAIN) {
		const uint32_t base = xsdk_xsc_operand(ptr, 0);
		int64_t comp = 0;
		if (!const_val(l, xsdk_xsc_operand(ptr, 1), &comp))
			return origin((XscOperand){ 0 }, 0);
		if (base < limit && l->local_values[base].kind != XSC_OPERAND_NONE)
			return origin(l->local_values[base], comp);
		if (base < limit && l->local_store[base])
			return origin(xsdk_xsc_lower_operand(l, l->local_store[base]), comp);
		if (base < limit && l->inputs[base] != XSC_NONE)
			return origin(xsc_reg(l->inputs[base]), comp);
		const XscRole *const role = xsdk_xsc_role(l->si, base);
		if (role->kind == XSC_ROLE_CONSTANT)
			return origin(xsc_const(role->a), comp);
	}
	if (src < limit && l->local_values[src].kind != XSC_OPERAND_NONE)
		return origin(l->local_values[src], XSC_BROADCAST);
	if (src < limit && l->local_store[src])
		return origin(xsdk_xsc_lower_operand(l, l->local_store[src]), XSC_BROADCAST);
	const XscRole *const role = xsdk_xsc_role(l->si, src);
	if (role->kind == XSC_ROLE_CONSTANT)
		return origin(xsc_const(role->a), 0);
	if (src < limit && l->inputs[src] != XSC_NONE)
		return origin(xsc_reg(l->inputs[src]), 0);
	*resolved = false;
	return origin((XscOperand){ 0 }, 0);
}

static XscOrigin scalar_origin_of(XscLower *l, uint32_t ssa)
{
	const XscInstr *const ins = xsdk_xsc_lower_result(l, ssa);
	if (!ins)
		return origin((XscOperand){ 0 }, 0);
	const uint32_t op = ins->opcode;
	if (op == SPV_COMPOSITE_EXTRACT) {
		const XscType *const from = xsdk_xsc_result_type(l, xsdk_xsc_operand(ins, 0));
		if (from && from->kind == XSC_TYPE_VECTOR && xsdk_xsc_operand_count(ins) == 2)
			return origin(xsdk_xsc_lower_operand(l, xsdk_xsc_operand(ins, 0)), xsdk_xsc_operand(ins, 1));
	}
	if (op == SPV_LOAD) {
		bool resolved;
		const XscOrigin found = load_origin(l, ssa, ins, &resolved);
		if (resolved || xsc_failed(l))
			return found;
	}
	// An integer made a float, as float(gl_InstanceIndex) is, or a scalar a hardware loop carries, made of integers:
	// from x, which each fills at least.
	if (op == SPV_CONVERT_S_TO_F || op == XSC_OP_LOOP_PHI || op == XSC_OP_LOOP_RESULT)
		return origin(xsdk_xsc_lower_operand(l, ssa), 0);
	const bool broadcast = op == SPV_DOT || op == SPV_CONSTANT || op == SPV_CONSTANT_TRUE || op == SPV_CONSTANT_FALSE ||
		op == SPV_UNDEF || op == SPV_F_ADD || op == SPV_F_SUB || op == SPV_F_MUL || op == SPV_F_DIV ||
		op == SPV_F_MOD || op == SPV_F_NEGATE || op == SPV_EXT_INST || boolean_op(op) || is_comparison(op);
	if (broadcast)
		return origin(xsdk_xsc_lower_operand(l, ssa), XSC_BROADCAST);
	xsdk_xsc_lower_refuse(l, "cannot resolve scalar %%%u", (unsigned)ssa);
	return origin((XscOperand){ 0 }, 0);
}

XscOrigin xsdk_xsc_scalar_origin(XscLower *l, uint32_t ssa)
{
	if (!xsdk_xsc_enter(l))
		return origin((XscOperand){ 0 }, 0);
	const XscOrigin res = scalar_origin_of(l, ssa);
	l->depth--;
	return res;
}

// ---- constructs and values (lower.py emit_construct, emit_value) ----

// A lane of a construct: a literal, a component of a register, or undefined, a component of an output or a local the
// shader never stores (xsc_unroll.c, set_component).
typedef struct {
	bool literal;
	bool undefined;
	double value;
	XscOrigin origin;
} Part;

// A construct's parts, a lane each; into an export, a 0 or 1 is a literal the export writes itself.
static Part *construct_parts(XscLower *l, const XscInstr *ins, bool export_, uint32_t *n)
{
	const uint32_t *const ops = xsdk_xsc_operands(ins, n);
	Part *const parts = xsdk_xsc_alloc(l->x, ((size_t)*n + 1) * sizeof *parts);
	for (uint32_t i = 0; parts && i < *n; i++) {
		const XscInstr *const lane = xsdk_xsc_by_result(l->m, ops[i]);
		parts[i].undefined = lane && lane->opcode == SPV_UNDEF;
		if (parts[i].undefined)
			continue;
		if (export_ && xsdk_xsc_float_const01(l, ops[i], &parts[i].value)) {
			parts[i].literal = true;
			continue;
		}
		parts[i].origin = xsdk_xsc_scalar_origin(l, ops[i]);
		if (xsc_failed(l))
			return NULL;
	}
	return parts;
}

// A vertex input's components, a float's or a float vector's; 4 for any other type.
static int64_t input_width(XscLower *l, int64_t reg)
{
	const int64_t pointee = l->si->vfetch[reg].var->pointee;
	const XscType *const t = pointee == XSC_NONE ? NULL : xsdk_xsc_type(l->m, l->types, (uint64_t)pointee);
	const bool vector = t && t->kind == XSC_TYPE_VECTOR;
	const XscType *const comp = vector ? xsdk_xsc_type(l->m, l->types, t->comp) : t;
	return !comp || comp->kind != XSC_TYPE_FLOAT ? 4 : vector ? t->count : 1;
}

static XscOp *input_fetch(const XscProgram *p, int64_t reg)
{
	for (size_t si = 0; si < p->stage_count; si++) {
		for (size_t i = 0; i < p->stages[si].count; i++) {
			if (p->stages[si].ops[i]->kind == XSC_OP_VFETCH && p->stages[si].ops[i]->fetch.dest == reg)
				return p->stages[si].ops[i];
		}
	}
	return NULL;
}

// The vertex input a construct is, each part the input's component in its lane or a 0 or 1 past its components, which
// its fetch writes (xenia:src/xenia/gpu/ucode.h:677-692) and the runtime's patch keeps (src/shader.c); XSC_NONE if not.
static int64_t fetched_construct(XscLower *l, const XscInstr *ins, const Part *parts)
{
	const XscType *const t = xsdk_xsc_result_type(l, ins->result_id);
	uint32_t n;
	const uint32_t *const ops = xsdk_xsc_operands(ins, &n);
	if (!l->vertex || !l->p->optimize || !t || t->kind != XSC_TYPE_VECTOR || n > 4)
		return XSC_NONE;
	double values[4] = { 0 };
	bool literal[4] = { false };
	int64_t reg = XSC_NONE;
	for (uint32_t i = 0; i < n; i++) {
		literal[i] = xsdk_xsc_float_const01(l, ops[i], &values[i]);
		const XscOrigin *const o = &parts[i].origin;
		if (literal[i] || parts[i].undefined)
			continue;
		if (o->o.kind != XSC_OPERAND_REG || o->comp != (int64_t)i || o->o.value >= (int64_t)l->si->vfetch_count ||
			(reg != XSC_NONE && o->o.value != reg))
			return XSC_NONE;
		reg = o->o.value;
	}
	XscOp *const fetch = reg == XSC_NONE ? NULL : input_fetch(l->p, reg);
	if (!fetch)
		return XSC_NONE;
	const int64_t width = input_width(l, reg);
	int64_t swizzle = fetch->fetch.dest_swizzle;
	for (uint32_t i = 0; i < n; i++) {
		if (!literal[i])
			continue;
		const int64_t want = values[i] == 1.0 ? FETCH_ONE : FETCH_ZERO;
		const int64_t now = swizzle >> (3 * i) & 7;
		// A lane the input has, a lane another construct gave the other constant, and -0, which the fetch's 0 isn't.
		if ((int64_t)i < width || (now != (int64_t)i && now != want) || signbit(values[i]))
			return XSC_NONE;
		swizzle = (swizzle & ~((int64_t)7 << (3 * i))) | want << (3 * i);
	}
	fetch->fetch.dest_swizzle = swizzle;
	return reg;
}

// Whether lane k is its register's own component, or one in every component, and the register is lane j's.
static bool in_place(const Part *parts, uint32_t j, uint32_t k)
{
	const Part *const p = &parts[k];
	return !p->literal && operand_equal(p->origin.o, parts[j].origin.o) &&
		(p->origin.comp == (int64_t)k || p->origin.comp == XSC_BROADCAST);
}

// A lane left undefined takes what costs nothing: the 0 of an export that writes 0s or 1s of its own, or whatever the
// copy into the lane beside it brings.
static bool emit_parts(XscLower *l, const Part *parts, uint32_t n, int64_t dst_reg, bool export_)
{
	int64_t zero_mask = 0, one_mask = 0, undefined = 0;
	for (uint32_t i = 0; i < n; i++) {
		if (parts[i].literal && is_zero(parts[i].value))
			zero_mask |= (int64_t)1 << i;
		if (parts[i].literal && is_one(parts[i].value))
			one_mask |= (int64_t)1 << i;
		if (parts[i].undefined)
			undefined |= (int64_t)1 << i;
	}
	if (zero_mask || one_mask) {
		if (!xsdk_xsc_emit_export_constants(l, dst_reg, zero_mask | undefined, one_mask))
			return false;
		undefined = 0;
	}
	uint32_t j = 0;
	while (j < n) {
		if (parts[j].literal || parts[j].undefined) {
			j++;
			continue;
		}
		const bool run = in_place(parts, j, j);
		int64_t mask = (int64_t)1 << j | (undefined & (((int64_t)1 << j) - 1));
		uint32_t k = j + 1;
		for (; k < n && (undefined >> k & 1 || (run && in_place(parts, j, k))); k++)
			mask |= (int64_t)1 << k;
		undefined &= ~mask;
		const XscSrc s = xsc_src(parts[j].origin.o, false, component_swizzle(parts[j].origin.comp, j));
		const XscSrc copy[2] = { s, s };
		if (!xsdk_xsc_emit(l, XSC_VECTOR_MAX, copy, 2, dst_reg, export_, mask, false))
			return false;
		j = k;
	}
	return true;
}

bool xsdk_xsc_emit_construct(XscLower *l, const XscInstr *ins, int64_t dst_reg, bool export_)
{
	uint32_t n;
	const Part *const parts = construct_parts(l, ins, export_, &n);
	return parts && emit_parts(l, parts, n, dst_reg, export_);
}

// A construct's value in register r, or the vertex input it is.
static XscOperand construct_value(XscLower *l, const XscInstr *ins, int64_t r)
{
	uint32_t n;
	const Part *const parts = construct_parts(l, ins, false, &n);
	if (!parts)
		return (XscOperand){ 0 };
	const int64_t input = fetched_construct(l, ins, parts);
	if (input != XSC_NONE)
		return xsc_reg(input);
	return emit_parts(l, parts, n, r, false) ? xsc_reg(r) : (XscOperand){ 0 };
}

static bool export_constant_vector(XscLower *l, uint32_t ssa, int64_t dst, bool *done)
{
	*done = false;
	double vals[CONST_VECTOR_CAPACITY];
	const int count = const_vector(l, ssa, vals, CONST_VECTOR_CAPACITY);
	if (count < 0 || count > CONST_VECTOR_CAPACITY)
		return true;
	int64_t zero_mask = 0, one_mask = 0;
	for (int i = 0; i < count; i++) {
		if (!is_zero(vals[i]) && !is_one(vals[i]))
			return true;
		if (is_zero(vals[i]))
			zero_mask |= (int64_t)1 << i;
		else
			one_mask |= (int64_t)1 << i;
	}
	*done = true;
	return xsdk_xsc_emit_export_constants(l, dst, zero_mask, one_mask);
}

static bool emit_arithmetic_value(XscLower *l, const XscInstr *vi, int64_t dst, bool export_)
{
	const uint32_t a = xsdk_xsc_operand(vi, 0);
	const uint32_t b = xsdk_xsc_operand(vi, 1);
	switch (vi->opcode) {
	case SPV_F_ADD:
	case SPV_F_SUB:
	case SPV_F_MUL:
		return xsdk_xsc_binop(l, vi->opcode, a, b, dst, export_, false) != XSC_NONE || !xsc_failed(l);
	case SPV_VECTOR_TIMES_SCALAR:
		return vts(l, a, b, dst, export_) != XSC_NONE || !xsc_failed(l);
	case SPV_DOT:
		return dot(l, a, b, dst, export_) != XSC_NONE || !xsc_failed(l);
	case SPV_F_DIV:
		return fdiv(l, a, b, dst, export_) != XSC_NONE || !xsc_failed(l);
	case SPV_F_MOD:
		return fmod_value(l, a, b, dst, export_) != XSC_NONE || !xsc_failed(l);
	default:
		return xsdk_xsc_extinst(l, vi, dst, export_) != XSC_NONE || !xsc_failed(l);
	}
}

bool xsdk_xsc_emit_value(XscLower *l, uint32_t ssa, int64_t dst, bool export_, bool export_position)
{
	const XscInstr *const vi = xsdk_xsc_lower_result(l, ssa);
	if (!vi)
		return false;
	const uint32_t op = vi->opcode;
	if (export_ && (op == SPV_CONSTANT || op == SPV_CONSTANT_COMPOSITE)) {
		bool done;
		if (!export_constant_vector(l, ssa, dst, &done))
			return false;
		if (done)
			return true;
	}
	const uint32_t a = xsdk_xsc_operand(vi, 0);
	const uint32_t b = xsdk_xsc_operand(vi, 1);
	if (op == SPV_SELECT && xsdk_xsc_is_merge(l, ssa))
		return xsdk_xsc_emit_merge(l, ssa, dst, export_);
	if (op == SPV_COMPOSITE_CONSTRUCT)
		return xsdk_xsc_emit_construct(l, vi, dst, export_);
	// Into an export but the position's, a matrix's product goes by a register of its own, below.
	const bool direct = export_position || !export_;
	if (op == SPV_MATRIX_TIMES_VECTOR && direct)
		return xsdk_xsc_emit_mat_vec(l, a, b, dst, export_position) != XSC_NONE || !xsc_failed(l);
	if (op == SPV_VECTOR_TIMES_MATRIX && direct)
		return xsdk_xsc_emit_vec_mat(l, a, b, dst, export_position) != XSC_NONE || !xsc_failed(l);
	if (op == SPV_MATRIX_TIMES_MATRIX)
		return xsdk_xsc_lower_refuse(l, "cannot export a matrix value");
	if (op == SPV_F_ADD || op == SPV_F_SUB || op == SPV_F_MUL || op == SPV_VECTOR_TIMES_SCALAR || op == SPV_DOT ||
		op == SPV_F_DIV || op == SPV_F_MOD || op == SPV_EXT_INST)
		return emit_arithmetic_value(l, vi, dst, export_);
	// A constant goes straight to the export, as xsdk's constant shaders do (tools/gen_constant_shaders.py).
	const XscOperand r = xsdk_xsc_lower_operand(l, ssa);
	if (xsc_failed(l))
		return false;
	const XscSrc ops[2] = { xsc_src(r, false, 0), xsc_src(r, false, 0) };
	return xsdk_xsc_emit(l, XSC_VECTOR_MAX, ops, 2, dst, export_, 0xF, false);
}
