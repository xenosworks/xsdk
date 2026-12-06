#include <math.h>
#include <stdint.h>
#include <string.h>

#include "tests.h"

// src/math.c's replacements for newlib's fabs, floor, ceil, trunc, sin and cos, against glibc's results.

static uint64_t bits(double d)
{
	uint64_t u;
	memcpy(&u, &d, sizeof u);
	return u;
}

static double from_bits(uint64_t u)
{
	double d;
	memcpy(&d, &u, sizeof d);
	return d;
}

// Within one unit in the last place: for doubles of one sign, adjacent bit patterns are adjacent values.
static bool within_ulp(double got, uint64_t want)
{
	const uint64_t g = bits(got);
	return g == want || ((g ^ want) >> 63 == 0 && (g - want == 1 || want - g == 1));
}

// Argument, sin and cos from glibc 2.39 on x86-64, across pi/4, 2^20 * pi/2 and up to the largest double.
static const uint64_t trig_cases[][3] = {
	{ 0x3FB999999999999Aull, 0x3FB98EAECB8BCB2Cull, 0x3FEFD712F9A817C1ull },
	{ 0xBFE0000000000000ull, 0xBFDEAEE8744B05F0ull, 0x3FEC1528065B7D50ull },
	{ 0x3FE921FB54442D18ull, 0x3FE6A09E667F3BCCull, 0x3FE6A09E667F3BCDull },
	{ 0x3FE921FB54442D19ull, 0x3FE6A09E667F3BCDull, 0x3FE6A09E667F3BCCull },
	{ 0x3FF0000000000000ull, 0x3FEAED548F090CEEull, 0x3FE14A280FB5068Cull },
	{ 0x4004000000000000ull, 0x3FE326AF0DCFCAB1ull, 0xBFE9A2F7EF858B7Dull },
	{ 0xC00921F9F01B866Eull, 0xBEC6428A6AA44CD0ull, 0xBFEFFFFFFFFF8420ull },
	{ 0x4059133333333333ull, 0xBFCD4D2653B399CEull, 0x3FEF267825DDB65Full },
	{ 0xC0877CA1A0034A9Aull, 0x3FE5895189EA57E0ull, 0xBFE7AB0ED48135B4ull },
	{ 0x40AF400000000000ull, 0xBFE5DF43592CA7C8ull, 0xBFE75BB9B9E2839Full },
	{ 0x40F86A0000000000ull, 0x3FA24DAA9C527E96ull, 0xBFEFFAC3841B3DA7ull },
	{ 0x413921FAE6666666ull, 0xBFDAA193EF3E2661ull, 0x3FED19186AE7DE36ull },
	{ 0x413921FB00000000ull, 0xBFD4B02E5BE91E9Eull, 0x3FEE4831257A62DAull },
	{ 0x413921FB80000000ull, 0x3FC5C2B9114232E8ull, 0x3FEF88C02FFC9F9Eull },
	{ 0xC13921FC00000000ull, 0xBFE3E479A61836EBull, 0x3FE910D18D26C0D4ull },
	{ 0x413E848000000000ull, 0xBFE4FB9C969BA6EFull, 0x3FE82908D6687144ull },
	{ 0x416312D000000000ull, 0x3FDAEA414A8A3352ull, 0xBFED085BE7A8F4A1ull },
	{ 0xC16312D000000000ull, 0xBFDAEA414A8A3352ull, 0xBFED085BE7A8F4A1ull },
	{ 0x419D6F34547DF3B6ull, 0x3FEFFEB69ED066B7ull, 0x3F9225EA4D3E30C4ull },
	{ 0xC1E65A0BC0000000ull, 0xBFEF958B458CC91Bull, 0xBFC4917F746FA4F0ull },
	{ 0x430C6BF526340000ull, 0x3FEB76F88136CEBAull, 0xBFE06C154609D33Full },
	{ 0x4480F0CF064DD592ull, 0xBFEB453AB76BF397ull, 0x3FE0BE2CEF01C8F4ull },
	{ 0xC480F0CF064DD592ull, 0x3FEB453AB76BF397ull, 0x3FE0BE2CEF01C8F4ull },
	{ 0x54B249AD2594C37Dull, 0xBFD85C5E5B929359ull, 0x3FED9757496841F5ull },
	{ 0x7E37E43C8800759Cull, 0xBFEA2C16B010E385ull, 0xBFE2699022ADC4C1ull },
	{ 0xFFEFFFFFFFFFFFFFull, 0xBF7452FC98B34E97ull, 0xBFEFFFE62ECFAB75ull },
	{ 0x401921FB54442D18ull, 0xBCB1A62633145C07ull, 0x3FF0000000000000ull },
	{ 0x401C463ABECCB2BBull, 0x3FE6A09E667F3BCBull, 0x3FE6A09E667F3BCEull },
	{ 0x41032CBD0FBA43A8ull, 0x3DAAA8ECFB27878Aull, 0x3FF0000000000000ull },
	{ 0x01A56E1FC2F8F359ull, 0x01A56E1FC2F8F359ull, 0x3FF0000000000000ull },
	{ 0x0000000000000001ull, 0x0000000000000001ull, 0x3FF0000000000000ull },
};

enum { TRIG_CASES = sizeof trig_cases / sizeof trig_cases[0] };

static bool same(double got, double want)
{
	return bits(got) == bits(want);
}

void test_math(void)
{
	// volatile keeps the compiler from folding the calls at build time.
	volatile double minus_half = -0.5, minus_zero = -0.0, big = 0x1p52 - 0.5, inf = __builtin_inf(),
					nan_value = __builtin_nan("");
	check("math: fabs and fabsf clear the sign, of -0 too",
		same(fabs(minus_zero), 0.0) && fabs(minus_half) == 0.5 && fabsf((float)minus_half) == 0.5f);
	check("math: floor, ceil and trunc round below, above and toward 0, keeping -0",
		floor(minus_half) == -1.0 && same(ceil(minus_half), -0.0) && same(trunc(minus_half), -0.0) &&
			same(floor(minus_zero), -0.0) && floor(big) == 0x1p52 - 1 && ceil(big) == 0x1p52 &&
			trunc(-big) == -(0x1p52 - 1) && floor(inf) == inf && isnan(ceil(nan_value)));
	int sin_far = 0, cos_far = 0;
	for (int i = 0; i < TRIG_CASES; i++) {
		volatile double x = from_bits(trig_cases[i][0]);
		sin_far += !within_ulp(sin(x), trig_cases[i][1]);
		cos_far += !within_ulp(cos(x), trig_cases[i][2]);
	}
	check("math: sin within an ulp of glibc's, from 5e-324 to the largest double", sin_far == 0);
	check("math: cos within an ulp of glibc's, from 5e-324 to the largest double", cos_far == 0);
	check("math: sin and cos of infinities and NaN are NaN",
		isnan(sin(inf)) && isnan(cos(-inf)) && isnan(sin(nan_value)) && isnan(cos(nan_value)));
}
