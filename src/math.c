#include <math.h>

// These replace newlib's, which move a double's bits through memory: a load-hit-store on Xenon (docs/HARDWARE.md).
// libxsdk.a comes before -lm, so libm's own calls get them too.

double fabs(double x)
{
	return __builtin_fabs(x);
}

float fabsf(float x)
{
	return __builtin_fabsf(x);
}

// At 2^52 and above every double is whole.
static const double two52 = 4503599627370496.0;

// Rounds |x| < 2^52 to a whole number in the default rounding mode, to nearest (Xenon has no fri* instructions).
static double round_nearest(double x)
{
	return x >= 0 ? (x + two52) - two52 : (x - two52) + two52;
}

double floor(double x)
{
	if (!(__builtin_fabs(x) < two52) || x == 0)
		return x;
	double r = round_nearest(x);
	if (r > x)
		r -= 1.0;
	return r;
}

double ceil(double x)
{
	if (!(__builtin_fabs(x) < two52) || x == 0)
		return x;
	double r = round_nearest(x);
	if (r < x)
		r += 1.0;
	return r == 0 && x < 0 ? -0.0 : r;
}

double trunc(double x)
{
	if (!(__builtin_fabs(x) < two52) || x == 0)
		return x;
	double r = round_nearest(x);
	if (x > 0 && r > x)
		r -= 1.0;
	else if (x < 0 && r < x)
		r += 1.0;
	return r == 0 && x < 0 ? -0.0 : r;
}

// sin and cos follow fdlibm (newlib:libm/math/k_sin.c, k_cos.c, e_rem_pio2.c; the cos kernel as musl revised it,
// musl:src/math/__cos.c), which carries this notice:
//
// Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
//
// Developed at SunPro, a Sun Microsystems, Inc. business.
// Permission to use, copy, modify, and distribute this
// software is freely granted, provided that this notice
// is preserved.

static inline __attribute__((always_inline)) double kernel_sin(double x, double y, int has_tail)
{
	static const double S1 = -1.66666666666666324348e-01, S2 = 8.33333333332248946124e-03,
						S3 = -1.98412698298579493134e-04, S4 = 2.75573137070700676789e-06,
						S5 = -2.50507602534068634195e-08, S6 = 1.58969099521155010221e-10;
	const double z = x * x, w = z * z, v = z * x;
	const double r = S2 + z * (S3 + z * S4) + z * w * (S5 + z * S6);
	if (!has_tail)
		return x + v * (S1 + z * r);
	return x - ((z * (0.5 * y - v * r) - y) - v * S1);
}

static inline __attribute__((always_inline)) double kernel_cos(double x, double y)
{
	static const double C1 = 4.16666666666666019037e-02, C2 = -1.38888888888741095749e-03,
						C3 = 2.48015872894767294178e-05, C4 = -2.75573143513906633035e-07,
						C5 = 2.08757232129817482790e-09, C6 = -1.13596475577881948265e-11;
	const double z = x * x, w = z * z;
	const double r = z * (C1 + z * (C2 + z * C3)) + w * w * (C4 + z * (C5 + z * C6));
	const double hz = 0.5 * z, one_minus = 1.0 - hz;
	return one_minus + (((1.0 - one_minus) - hz) + (z * r - x * y));
}

extern int __ieee754_rem_pio2(double x, double *y);

// Adding and taking away 1.5 * 2^52 rounds |x| < 2^51 to a whole number.
static const double toint = 6755399441055744.0;

// c >= 0 ? a : b, NaN giving b, without the branch a floating-point compare costs on Xenon (docs/HARDWARE.md).
static inline double select_nonnegative(double c, double a, double b)
{
#ifdef __PPC__
	double r;
	__asm__("fsel %0,%1,%2,%3" : "=f"(r) : "f"(c), "f"(a), "f"(b));
	return r;
#else
	return c >= 0 ? a : b;
#endif
}

// x - n * pi/2 as *y0 + *y1 for pi/4 < |x| < 2^20 * pi/2, by all three of fdlibm's steps; returns n mod 4.
static inline __attribute__((always_inline)) double reduce_pio2(double x, double *y0, double *y1)
{
	static const double invpio2 = 6.36619772367581382433e-01, pio2_1 = 1.57079632673412561417e+00,
						pio2_2 = 6.07710050630396597660e-11, pio2_3 = 2.02226624871116645580e-21,
						pio2_3t = 8.47842766036889956997e-32;
	const double fn = (x * invpio2 + toint) - toint;
	double r = x - fn * pio2_1, w, t;
	t = r;
	w = fn * pio2_2;
	r = t - w;
	// fdlibm drops this rounding error, taking the third step only when the second was exact.
	const double error2 = (t - r) - w;
	t = r;
	w = fn * pio2_3;
	r = t - w;
	w = fn * pio2_3t - ((t - r) - w) - error2;
	const double head = r - w;
	*y0 = head;
	*y1 = (r - head) - w;
	// n mod 4 is n - 4 floor(n / 4), and floor(n / 4) is n / 4 - 3/8 rounded.
	return fn - 4.0 * (((fn * 0.25 - 0.375) + toint) - toint);
}

static inline double by_quadrant(double q, double v0, double v1, double v2, double v3)
{
	return select_nonnegative(q - 1.5, select_nonnegative(q - 2.5, v3, v2), select_nonnegative(q - 0.5, v1, v0));
}

// Past pi/4 and below 2^20 * pi/2 in one compare: pi/4 and below, NaN and infinities select 2^21.
static inline int in_fast_range(double a)
{
	return select_nonnegative(a - 0x1.921fb54442d19p-1, a, 0x1p21) < 1647099.0;
}

// sin (offset 0) or cos (offset 1) past 2^20 * pi/2, through newlib's reduction, kept out of line.
static __attribute__((noinline)) double sin_cos_huge(double x, int offset)
{
	double y[2];
	const int n = __ieee754_rem_pio2(x, y) + offset;
	switch (n & 3) {
	case 0:
		return kernel_sin(y[0], y[1], 1);
	case 1:
		return kernel_cos(y[0], y[1]);
	case 2:
		return -kernel_sin(y[0], y[1], 1);
	default:
		return -kernel_cos(y[0], y[1]);
	}
}

double sin(double x)
{
	const double a = __builtin_fabs(x);
	if (__builtin_expect(in_fast_range(a), 1)) {
		double y0, y1;
		const double q = reduce_pio2(x, &y0, &y1);
		const double s = kernel_sin(y0, y1, 1), c = kernel_cos(y0, y1);
		return by_quadrant(q, s, c, -s, -c);
	}
	if (a <= 7.85398163397448278999e-01) {
		if (a < 0x1p-26)
			return x;
		return kernel_sin(x, 0.0, 0);
	}
	if (!(a < __builtin_inf()))
		return x - x;
	return sin_cos_huge(x, 0);
}

double cos(double x)
{
	const double a = __builtin_fabs(x);
	if (__builtin_expect(in_fast_range(a), 1)) {
		double y0, y1;
		const double q = reduce_pio2(x, &y0, &y1);
		const double s = kernel_sin(y0, y1, 1), c = kernel_cos(y0, y1);
		return by_quadrant(q, c, -s, -c, s);
	}
	if (a <= 7.85398163397448278999e-01) {
		if (a < 0x1p-27)
			return 1.0;
		return kernel_cos(x, 0.0);
	}
	if (!(a < __builtin_inf()))
		return x - x;
	return sin_cos_huge(x, 1);
}
