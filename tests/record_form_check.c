#include "tests.h"

// A 64-bit value GCC must test whole; the Makefile checks it with the configured toolchain, and test_image runs it.
uint64_t record_form_check(uint64_t value, void (*visit)(uint64_t))
{
	if (value)
		visit(value);
	return value;
}
