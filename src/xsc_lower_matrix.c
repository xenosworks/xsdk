#include "xsc_lower.h"

// Matrix values as a register a row, or a column where the matrix is marked so, as lower.py's ValueLowerer lowers them.

enum {
	GLSL_MATRIX_INVERSE = 34,
};

static int64_t done(bool ok, int64_t reg)
{
	return ok ? reg : XSC_NONE;
}

static bool square(size_t n)
{
	return n >= 2 && n <= XSC_MATRIX_ROWS;
}

static XscMatrix *new_matrix(XscLower *l, size_t count)
{
	XscMatrix *const mat = xsdk_xsc_alloc(l->x, sizeof *mat);
	if (mat)
		mat->count = count;
	return mat;
}

static bool rows_in_registers(XscLower *l, const XscMatrix *in, XscOperand *rows)
{
	for (size_t i = 0; i < in->count; i++) {
		rows[i] = xsdk_xsc_to_reg(l, in->rows[i]);
		if (xsc_failed(l))
			return false;
	}
	return true;
}

static bool is_col_major(XscLower *l, uint32_t mat, bool *col)
{
	if (!xsdk_xsc_matrix_operands(l, mat))
		return false;
	*col = l->col_major[mat];
	return true;
}

// The constant registers a uniform matrix sits in, a block's, or a local's value.
static const XscMatrix *load_matrix(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	const uint32_t src = xsdk_xsc_operand(ins, 0);
	XscBlockAccess access;
	bool found;
	if (!xsdk_xsc_block_access(l, src, &access, &found))
		return NULL;
	if (found)
		return xsdk_xsc_block_matrix(l, ssa, &access);
	// A local's value, held as it was stored: as columns if it was.
	if (src < l->m->id_limit && l->local_store[src]) {
		const uint32_t stored = l->local_store[src];
		const XscMatrix *const mat = xsdk_xsc_matrix_operands(l, stored);
		if (mat)
			l->col_major[ssa] = l->col_major[stored];
		return mat;
	}
	const XscRole *const role = xsdk_xsc_role(l->si, src);
	// A pixel shader's matrix input, a column an interpolator from its first (xsc_resolve.c, add_varying).
	if (role->kind == XSC_ROLE_INTERP_IN) {
		const XscType *const t = xsdk_xsc_result_type(l, ssa);
		XscMatrix *const mat = t ? new_matrix(l, t->count) : NULL;
		for (size_t i = 0; mat && i < mat->count; i++)
			mat->rows[i] = xsc_reg(l->inputs[src] + (int64_t)i);
		l->col_major[ssa] = mat != NULL;
		return mat;
	}
	if (role->kind != XSC_ROLE_CONSTANT) {
		xsdk_xsc_lower_refuse(l, "matrix operand must be a uniform Load");
		return NULL;
	}
	if (!square((size_t)role->b)) {
		xsdk_xsc_lower_refuse(l, "matrix operand expects mat2/3/4, got %lld regs", (long long)role->b);
		return NULL;
	}
	XscMatrix *const mat = new_matrix(l, (size_t)role->b);
	for (size_t i = 0; mat && i < mat->count; i++)
		mat->rows[i] = xsc_const(role->a + (int64_t)i);
	return mat;
}

// Row i of the result is column i of M: component i of every row.
static const XscMatrix *emit_transpose(XscLower *l, uint32_t mat_ssa)
{
	const XscMatrix *const in = xsdk_xsc_matrix_operands(l, mat_ssa);
	if (!in)
		return NULL;
	const size_t n = in->count;
	if (!square(n)) {
		xsdk_xsc_lower_refuse(l, "transpose expects mat2/3/4, got %zu", n);
		return NULL;
	}
	XscOperand rows[XSC_MATRIX_ROWS];
	XscMatrix *const out = new_matrix(l, n);
	if (!rows_in_registers(l, in, rows) || !out)
		return NULL;
	for (size_t i = 0; i < n; i++) {
		const int64_t r = xsdk_xsc_fresh(l);
		for (size_t j = 0; j < n; j++) {
			const XscSrc s = xsc_src(rows[j], false, (((int64_t)i - (int64_t)j) & 3) << (2 * j));
			if (!xsc_emit2(l, XSC_VECTOR_MAX, s, s, r, false, (int64_t)1 << j))
				return NULL;
		}
		out->rows[i] = xsc_reg(r);
	}
	return out;
}

int64_t xsdk_xsc_cross(XscLower *l, XscOperand a, XscOperand b)
{
	static const int64_t yzx_idxs[] = { 1, 2, 0, 0 };
	static const int64_t zxy_idxs[] = { 2, 0, 1, 0 };
	const int64_t yzx = xsdk_xsc_swz(yzx_idxs, 4);
	const int64_t zxy = xsdk_xsc_swz(zxy_idxs, 4);
	const int64_t tc = xsdk_xsc_fresh(l);
	if (!xsc_emit2(l, XSC_VECTOR_MUL, xsc_src(a, false, zxy), xsc_src(b, false, yzx), tc, false, 0xF))
		return XSC_NONE;
	const int64_t out = xsdk_xsc_fresh(l);
	const XscSrc minus_tc = xsc_negated(xsc_reg(tc));
	return done(
		xsc_emit3(l, XSC_VECTOR_MAD, xsc_src(a, false, yzx), xsc_src(b, false, zxy), minus_tc, out, false, 0xF), out);
}

// mat2: ad - bc; mat3: row0 . cross(row1, row2). A register with it in every component.
int64_t xsdk_xsc_emit_determinant(XscLower *l, uint32_t mat_ssa)
{
	const XscMatrix *const in = xsdk_xsc_matrix_operands(l, mat_ssa);
	XscOperand rows[XSC_MATRIX_ROWS];
	if (!in || !rows_in_registers(l, in, rows))
		return XSC_NONE;
	if (in->count == 2) {
		static const int64_t yx_idxs[] = { 1, 0, 0, 0 };
		const int64_t prod = xsdk_xsc_fresh(l);
		const XscSrc yx = xsc_src(rows[1], false, xsdk_xsc_swz(yx_idxs, 4));
		if (!xsc_emit2(l, XSC_VECTOR_MUL, xsc_plain(rows[0]), yx, prod, false, 0xF))
			return XSC_NONE;
		const int64_t r = xsdk_xsc_fresh(l);
		const XscSrc x = xsc_src(xsc_reg(prod), false, xsdk_xsc_bsw(0));
		const XscSrc minus_y = xsc_src(xsc_reg(prod), true, xsdk_xsc_bsw(1));
		return done(xsc_emit2(l, XSC_VECTOR_ADD, x, minus_y, r, false, 0xF), r);
	}
	if (in->count == 3) {
		const int64_t cr = xsdk_xsc_cross(l, rows[1], rows[2]);
		if (cr == XSC_NONE)
			return XSC_NONE;
		const int64_t r = xsdk_xsc_fresh(l);
		return done(xsc_emit2(l, XSC_VECTOR_DP3, xsc_plain(rows[0]), xsc_temp(cr), r, false, 0xF), r);
	}
	xsdk_xsc_lower_refuse(l, "determinant supports mat2/mat3");
	return XSC_NONE;
}

static bool scaled_into(XscLower *l, XscSrc src, int64_t idet, int64_t dst, int64_t mask)
{
	return xsc_emit2(l, XSC_VECTOR_MUL, src, xsc_temp(idet), dst, false, mask);
}

// (1/det) [[d, -b], [-c, a]].
static const XscMatrix *inverse2(XscLower *l, const XscOperand *rows, int64_t idet)
{
	XscMatrix *const out = new_matrix(l, 2);
	if (!out)
		return NULL;
	const int64_t r0 = xsdk_xsc_fresh(l);
	if (!scaled_into(l, xsc_src(rows[1], false, xsdk_xsc_bsw(1)), idet, r0, 0x1) ||
		!scaled_into(l, xsc_src(rows[0], true, xsdk_xsc_bsw(1)), idet, r0, 0x2))
		return NULL;
	const int64_t r1 = xsdk_xsc_fresh(l);
	if (!scaled_into(l, xsc_src(rows[1], true, xsdk_xsc_bsw(0)), idet, r1, 0x1) ||
		!scaled_into(l, xsc_src(rows[0], false, xsdk_xsc_bsw(0)), idet, r1, 0x2))
		return NULL;
	out->rows[0] = xsc_reg(r0);
	out->rows[1] = xsc_reg(r1);
	return out;
}

// The cofactors are the cross products of the other two rows; the inverse is their transpose over det.
static const XscMatrix *inverse3(XscLower *l, const XscOperand *rows, int64_t idet)
{
	XscMatrix *const out = new_matrix(l, 3);
	if (!out)
		return NULL;
	int64_t cof[3];
	for (int j = 0; j < 3; j++) {
		cof[j] = xsdk_xsc_cross(l, rows[(j + 1) % 3], rows[(j + 2) % 3]);
		if (cof[j] == XSC_NONE)
			return NULL;
	}
	for (int64_t i = 0; i < 3; i++) {
		const int64_t r = xsdk_xsc_fresh(l);
		for (int64_t j = 0; j < 3; j++) {
			if (!scaled_into(l, xsc_src(xsc_reg(cof[j]), false, ((i - j) & 3) << (2 * j)), idet, r, (int64_t)1 << j))
				return NULL;
		}
		out->rows[i] = xsc_reg(r);
	}
	return out;
}

static const XscMatrix *emit_inverse(XscLower *l, uint32_t mat_ssa)
{
	const XscMatrix *const in = xsdk_xsc_matrix_operands(l, mat_ssa);
	XscOperand rows[XSC_MATRIX_ROWS];
	if (!in || !rows_in_registers(l, in, rows))
		return NULL;
	const int64_t det = xsdk_xsc_emit_determinant(l, mat_ssa);
	if (det == XSC_NONE)
		return NULL;
	const int64_t idet = xsdk_xsc_emit_scalar(l, XSC_SCALAR_RCP, xsdk_xsc_fresh(l), xsc_reg(det), 3, 0xF);
	if (idet == XSC_NONE)
		return NULL;
	if (in->count == 2)
		return inverse2(l, rows, idet);
	if (in->count == 3)
		return inverse3(l, rows, idet);
	xsdk_xsc_lower_refuse(l, "inverse supports mat2/mat3");
	return NULL;
}

// (M * v)[i] = dot(v, row i), a dot product a component, as wide as v: a float4x3 by rows holds 4 in each of its 3.
static int64_t mat_vec_ops(
	XscLower *l, const XscMatrix *mat, XscOperand vec_op, int64_t width, int64_t dst, bool export_position)
{
	const size_t n = mat->count;
	if (!square(n) || width < 2 || width > XSC_MATRIX_ROWS) {
		xsdk_xsc_lower_refuse(l, "matrix-vector expects mat2/3/4, got %zu rows", n);
		return XSC_NONE;
	}
	const int64_t dp = width == 4 ? XSC_VECTOR_DP4 : width == 3 ? XSC_VECTOR_DP3 : XSC_VECTOR_DP2_ADD;
	const XscOperand v = xsdk_xsc_to_reg(l, vec_op);
	if (xsc_failed(l))
		return XSC_NONE;
	const int64_t target = export_position ? XSC_EXPORT_POSITION : dst != XSC_NONE ? dst : xsdk_xsc_fresh(l);
	for (size_t i = 0; i < n; i++) {
		const XscOperand row = mat->rows[i];
		if (row.kind != XSC_OPERAND_REG && row.kind != XSC_OPERAND_CONST) {
			xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "a matrix as a matrix row");
			return XSC_NONE;
		}
		XscAlu f = xsdk_xsc_template_dp4();
		f.vector_opcode = dp;
		f.vector_dest = target;
		f.is_export = export_position;
		f.vector_write_mask = (int64_t)1 << i;
		f.src_reg[0] = v.value;
		f.src_is_temp[0] = true;
		f.src_reg[1] = row.value;
		f.src_is_temp[1] = row.kind == XSC_OPERAND_REG;
		// dp2add adds src3: zero.
		if (width == 2) {
			static const double zero[4] = { 0, 0, 0, 0 };
			const int64_t z = xsdk_xsc_literal_reg(l, zero);
			if (z == XSC_NONE)
				return XSC_NONE;
			f.src_reg[2] = z;
			f.src_is_temp[2] = false;
			f.src_swizzle[2] = 0;
		}
		if (!xsdk_xsc_emit_alu(l, &f))
			return XSC_NONE;
	}
	return target;
}

// v * M = sum(row i * v[i]), multiply-adds; the position goes out through a temp.
static int64_t vec_mat_ops(XscLower *l, XscOperand vec_op, const XscMatrix *mat, int64_t dst, bool export_position)
{
	const size_t n = mat->count;
	if (!square(n)) {
		xsdk_xsc_lower_refuse(l, "vector-matrix expects mat2/3/4, got %zu rows", n);
		return XSC_NONE;
	}
	const XscOperand v = xsdk_xsc_to_reg(l, vec_op);
	if (xsc_failed(l))
		return XSC_NONE;
	const int64_t target = export_position || dst == XSC_NONE ? xsdk_xsc_fresh(l) : dst;
	if (!xsc_emit2(l, XSC_VECTOR_MUL, xsc_plain(mat->rows[0]), xsc_src(v, false, xsdk_xsc_bsw(0)), target, false, 0xF))
		return XSC_NONE;
	for (size_t i = 1; i < n; i++) {
		const XscSrc vi = xsc_src(v, false, xsdk_xsc_bsw((int64_t)i));
		if (!xsc_emit3(l, XSC_VECTOR_MAD, xsc_plain(mat->rows[i]), vi, xsc_temp(target), target, false, 0xF))
			return XSC_NONE;
	}
	if (export_position &&
		xsdk_xsc_emit_copy(l, xsc_reg(target), XSC_EXPORT_POSITION, true, false, 0, 0xF, false) == XSC_NONE)
		return XSC_NONE;
	return target;
}

// Over columns, M * v is v * M's multiply-adds and v * M is M * v's dot products.
int64_t xsdk_xsc_emit_mat_vec(XscLower *l, uint32_t mat, uint32_t vec, int64_t dst, bool export_position)
{
	bool col;
	if (!is_col_major(l, mat, &col))
		return XSC_NONE;
	const XscMatrix *const m = xsdk_xsc_matrix_operands(l, mat);
	const XscOperand v = xsdk_xsc_lower_operand(l, vec);
	if (xsc_failed(l))
		return XSC_NONE;
	const int64_t width = xsdk_xsc_vec_size(l, vec);
	return col ? vec_mat_ops(l, v, m, dst, export_position) : mat_vec_ops(l, m, v, width, dst, export_position);
}

int64_t xsdk_xsc_emit_vec_mat(XscLower *l, uint32_t vec, uint32_t mat, int64_t dst, bool export_position)
{
	bool col;
	if (!is_col_major(l, mat, &col))
		return XSC_NONE;
	const XscMatrix *const m = xsdk_xsc_matrix_operands(l, mat);
	const XscOperand v = xsdk_xsc_lower_operand(l, vec);
	if (xsc_failed(l))
		return XSC_NONE;
	const int64_t width = xsdk_xsc_vec_size(l, vec);
	return col ? mat_vec_ops(l, m, v, width, dst, export_position) : vec_mat_ops(l, v, m, dst, export_position);
}

// M's columns, out of its rows.
static const XscMatrix *columns_of(XscLower *l, uint32_t mat)
{
	const XscType *const t = xsdk_xsc_result_type(l, mat);
	XscMatrix *const out =
		t && t->kind == XSC_TYPE_MATRIX && t->count <= XSC_MATRIX_ROWS ? new_matrix(l, t->count) : NULL;
	for (uint32_t c = 0; out && c < t->count; c++) {
		out->rows[c] = xsdk_xsc_matrix_column(l, mat, c);
		if (xsc_failed(l))
			return NULL;
	}
	return out;
}

// A * B, column k A times column k of B, unless both are held by rows; then row k is row k of A times B.
static const XscMatrix *emit_mat_mat(XscLower *l, uint32_t ssa, uint32_t a, uint32_t b)
{
	const XscMatrix *lhs = xsdk_xsc_matrix_operands(l, a);
	const XscMatrix *rhs = lhs ? xsdk_xsc_matrix_operands(l, b) : NULL;
	bool col_a, col_b;
	if (!rhs || !is_col_major(l, a, &col_a) || !is_col_major(l, b, &col_b))
		return NULL;
	const bool col = col_a || col_b;
	if (col && !col_a)
		lhs = columns_of(l, a);
	if (col && !col_b)
		rhs = columns_of(l, b);
	const XscMatrix *const over = col ? rhs : lhs;
	const XscMatrix *const by = col ? lhs : rhs;
	XscMatrix *const out = over && by ? new_matrix(l, over->count) : NULL;
	if (!out)
		return NULL;
	for (size_t i = 0; i < over->count; i++) {
		const int64_t r = vec_mat_ops(l, over->rows[i], by, XSC_NONE, false);
		if (r == XSC_NONE)
			return NULL;
		out->rows[i] = xsc_reg(r);
	}
	l->col_major[ssa] = col;
	return out;
}

// Each row or column of M times a scalar, M's arrangement kept (SPIR-V 1.0, section 3.32.13, OpMatrixTimesScalar), as
// glslang makes PPSSPP's skinning matrix of each bone by its weight.
static const XscMatrix *scale_matrix(XscLower *l, uint32_t ssa, uint32_t mat_ssa, uint32_t scalar)
{
	const XscMatrix *const in = xsdk_xsc_matrix_operands(l, mat_ssa);
	if (!in)
		return NULL;
	const XscOperand by = xsdk_xsc_lower_operand(l, scalar);
	XscMatrix *const out = new_matrix(l, in->count);
	if (xsc_failed(l) || !out)
		return NULL;
	for (size_t i = 0; i < in->count; i++) {
		const int64_t r = xsdk_xsc_fresh(l);
		if (!xsc_emit2(l, XSC_VECTOR_MUL, xsc_plain(in->rows[i]), xsc_src(by, false, xsdk_xsc_bsw(0)), r, false, 0xF))
			return NULL;
		out->rows[i] = xsc_reg(r);
	}
	l->col_major[ssa] = l->col_major[mat_ssa];
	return out;
}

// Column c of a matrix value (OpCompositeExtract), as glslang takes a sum of matrices a column at a time: the register
// a matrix marked as columns holds it in, or else component c of every row, gathered as a transpose's row c is.
XscOperand xsdk_xsc_matrix_column(XscLower *l, uint32_t mat_ssa, uint32_t c)
{
	const XscMatrix *const in = xsdk_xsc_matrix_operands(l, mat_ssa);
	if (!in)
		return (XscOperand){ 0 };
	if (l->col_major[mat_ssa]) {
		if (c >= in->count) {
			xsdk_xsc_fail(l->x, XSDK_XSC_MALFORMED, "column %u of %%%u, which has %zu", (unsigned)c, (unsigned)mat_ssa,
				in->count);
			return (XscOperand){ 0 };
		}
		return in->rows[c];
	}
	XscOperand rows[XSC_MATRIX_ROWS];
	if (c >= XSC_MATRIX_ROWS || !rows_in_registers(l, in, rows))
		return (XscOperand){ 0 };
	const int64_t r = xsdk_xsc_fresh(l);
	for (size_t j = 0; j < in->count; j++) {
		const XscSrc s = xsc_src(rows[j], false, (((int64_t)c - (int64_t)j) & 3) << (2 * j));
		if (!xsc_emit2(l, XSC_VECTOR_MAX, s, s, r, false, (int64_t)1 << j))
			return (XscOperand){ 0 };
	}
	return xsc_reg(r);
}

// Column c of a construct, through a shuffle taking a prefix of one vector, as (float3x3)M takes M's: the matrix it's
// column c of, or 0.
static uint32_t column_of(XscLower *l, uint32_t column, uint32_t c)
{
	const XscInstr *ins = xsdk_xsc_by_result(l->m, column);
	uint32_t count;
	const uint32_t *const ops = ins ? xsdk_xsc_operands(ins, &count) : NULL;
	bool prefix = ins && ins->opcode == SPV_VECTOR_SHUFFLE && ops[0] == ops[1];
	for (uint32_t i = 2; prefix && i < count; i++)
		prefix = ops[i] == i - 2;
	if (prefix)
		ins = xsdk_xsc_by_result(l->m, ops[0]);
	if (!ins || ins->opcode != SPV_COMPOSITE_EXTRACT || xsdk_xsc_operand_count(ins) != 2 ||
		xsdk_xsc_operand(ins, 1) != c)
		return 0;
	const XscType *const from = xsdk_xsc_result_type(l, xsdk_xsc_operand(ins, 0));
	return from && from->kind == XSC_TYPE_MATRIX ? xsdk_xsc_operand(ins, 0) : 0;
}

// A matrix built of its columns (SPIR-V 1.0, section 3.32.12, OpCompositeConstruct): a leading block of one matrix's
// columns and rows, as a (float3x3) cast takes, is that matrix's first registers, its columns or rows as they are;
// any other, its columns' values, marked as columns.
static const XscMatrix *construct_matrix(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	uint32_t count;
	const uint32_t *const columns = xsdk_xsc_operands(ins, &count);
	uint32_t from = count ? column_of(l, columns[0], 0) : 0;
	for (uint32_t c = 1; from && c < count; c++)
		from = column_of(l, columns[c], c) == from ? from : 0;
	const XscMatrix *const whole = from ? xsdk_xsc_matrix_operands(l, from) : NULL;
	XscMatrix *const mat = count && count <= XSC_MATRIX_ROWS ? new_matrix(l, count) : NULL;
	if (!mat || xsc_failed(l))
		return NULL;
	if (whole) {
		const bool col = l->col_major[from];
		mat->count = col ? count : (size_t)xsdk_xsc_vec_size(l, columns[0]);
		if (mat->count > whole->count) {
			xsdk_xsc_fail(
				l->x, XSDK_XSC_MALFORMED, "%%%u takes more of %%%u than it holds", (unsigned)ssa, (unsigned)from);
			return NULL;
		}
		for (size_t i = 0; i < mat->count; i++)
			mat->rows[i] = whole->rows[i];
		l->col_major[ssa] = col;
		return mat;
	}
	for (uint32_t c = 0; c < count; c++) {
		mat->rows[c] = xsdk_xsc_lower_operand(l, columns[c]);
		if (xsc_failed(l))
			return NULL;
	}
	l->col_major[ssa] = true;
	return mat;
}

static const XscMatrix *resolve_matrix(XscLower *l, uint32_t ssa, const XscInstr *ins)
{
	const uint32_t a = xsdk_xsc_operand(ins, 0);
	if (ins->opcode == SPV_LOAD)
		return load_matrix(l, ssa, ins);
	if (ins->opcode == SPV_COMPOSITE_CONSTRUCT || ins->opcode == SPV_CONSTANT_COMPOSITE)
		return construct_matrix(l, ssa, ins);
	if (ins->opcode == SPV_MATRIX_TIMES_MATRIX)
		return emit_mat_mat(l, ssa, a, xsdk_xsc_operand(ins, 1));
	if (ins->opcode == SPV_MATRIX_TIMES_SCALAR)
		return scale_matrix(l, ssa, a, xsdk_xsc_operand(ins, 1));
	if (ins->opcode == SPV_TRANSPOSE) {
		bool col;
		if (!is_col_major(l, a, &col))
			return NULL;
		// A transpose of columns is the same registers read as rows.
		return col ? xsdk_xsc_matrix_operands(l, a) : emit_transpose(l, a);
	}
	if (ins->opcode == SPV_EXT_INST && xsdk_xsc_operand(ins, 1) == GLSL_MATRIX_INVERSE)
		return emit_inverse(l, xsdk_xsc_operand(ins, 2));
	char name[16];
	xsdk_xsc_lower_refuse(
		l, "v1 %s: unhandled matrix op %s", xsc_stage_name(l), xsdk_xsc_op_name(ins->opcode, name, sizeof name));
	return NULL;
}

const XscMatrix *xsdk_xsc_matrix_operands(XscLower *l, uint32_t ssa)
{
	if (ssa < l->m->id_limit && l->matrix_cache[ssa])
		return l->matrix_cache[ssa];
	const XscInstr *const ins = xsdk_xsc_by_result(l->m, ssa);
	if (!ins) {
		xsdk_xsc_lower_refuse(l, "%%%u is not a matrix value", (unsigned)ssa);
		return NULL;
	}
	if (!xsdk_xsc_enter(l))
		return NULL;
	const XscMatrix *const res = resolve_matrix(l, ssa, ins);
	l->depth--;
	if (res)
		l->matrix_cache[ssa] = res;
	return res;
}
