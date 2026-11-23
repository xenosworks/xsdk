#include <stdint.h>

#include "xsdk/export.h"

// A DLL that imports nothing and links no library, which dll_check loads after dll_target (tests/dll_check.c): elf2xex
// gives it no import libraries header.

enum {
	DLL_PROCESS_ATTACH = 1,
};

static uint32_t counter = 7;

uint32_t DllMain(void *module, uint32_t reason, void *reserved)
{
	(void)module;
	(void)reserved;
	if (reason == DLL_PROCESS_ATTACH)
		counter++;
	return 1;
}

uint32_t dll_plain_double(uint32_t value)
{
	return 2 * value;
}

uint32_t dll_plain_next(void)
{
	return ++counter;
}

XSDK_EXPORT(1, dll_plain_double);
XSDK_EXPORT(2, dll_plain_next);
