#include <math.h>
#include <stdint.h>

#include "probe.h"
#include "xsdk/log.h"

// The costs src/math.c avoids, timed on the console, and its sin against newlib's (build with XSDK_PROBE_NEWLIB_SIN).

enum { CALLS = 1000000 };

// newlib:libm/common/s_fabs.c: a store an integer load reads back, then the reverse.
__attribute__((noinline)) static double fabs_through_memory(double x)
{
	volatile union {
		double d;
		uint32_t words[2];
	} u = { x };
	u.words[0] &= 0x7FFFFFFF;
	return u.d;
}

__attribute__((noinline)) static double fabs_in_register(double x)
{
	return __builtin_fabs(x);
}

__attribute__((noinline)) static double pick_by_branch(double s)
{
	return s >= 0.25 ? s * 0.5 : s + 0.5;
}

__attribute__((noinline)) static double pick_by_fsel(double s)
{
	double r;
	__asm__("fsel %0,%1,%2,%3" : "=f"(r) : "f"(s - 0.25), "f"(s * 0.5), "f"(s + 0.5));
	return r;
}

__attribute__((noinline)) static double library_sin(double x)
{
	return sin(x);
}

#ifdef XSDK_PROBE_NEWLIB_SIN
double newlib_sin(double x);
#endif

static double tick_ns;

static void time_calls(const char *name, double (*f)(double))
{
	double s = 0;
	const uint32_t start = probe_time_base();
	for (int i = 1; i <= CALLS; i++)
		s += f(i * 0.001);
	xsdk_log_write(
		"sin probe: %-26s %6.1f ns a call (sum %.17g)", name, (probe_time_base() - start) * tick_ns / CALLS, s);
}

// Each call takes the last one's result, so a compare waits for it.
static void time_chain(const char *name, double (*f)(double))
{
	double s = 0.3;
	const uint32_t start = probe_time_base();
	for (int i = 0; i < CALLS; i++)
		s = f(s);
	xsdk_log_write(
		"sin probe: %-26s %6.1f ns a call (last %.17g)", name, (probe_time_base() - start) * tick_ns / CALLS, s);
}

int main(void)
{
	tick_ns = 1e9 / (double)KeQueryPerformanceFrequency();
	for (int pass = 0; pass < 2; pass++) {
		time_calls("fabs in a register", fabs_in_register);
		time_calls("fabs through memory", fabs_through_memory);
		time_chain("pick by a branch", pick_by_branch);
		time_chain("pick by fsel", pick_by_fsel);
		time_calls("sin", library_sin);
#ifdef XSDK_PROBE_NEWLIB_SIN
		time_calls("newlib's sin", newlib_sin);
#endif
	}
	return 0;
}
