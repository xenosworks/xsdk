#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "tests.h"

// volatile keeps the compiler from answering these checks at build time.
static const volatile char rodata_text[] = "rodata";
static volatile uint32_t data_word = 0x12345678;
static volatile uint32_t bss_words[1024];

static bool bss_is_zero(void)
{
	for (size_t i = 0; i < sizeof(bss_words) / sizeof(bss_words[0]); i++) {
		if (bss_words[i])
			return false;
	}
	return true;
}

static volatile uint64_t visited;

static void visit(uint64_t value)
{
	visited = value;
}

void test_image(void)
{
	check("read-only data", strcmp((const char *)rodata_text, "rodata") == 0);
	check("initialised data", data_word == 0x12345678);
	check("zeroed data", bss_is_zero());
	data_word = 0x9ABCDEF0;
	check("data is writable", data_word == 0x9ABCDEF0);
	const uint64_t low_word_zero = (uint64_t)1 << 32;
	check("64-bit values: one whose low word is zero isn't zero",
		record_form_check(low_word_zero, visit) == low_word_zero && visited == low_word_zero);
}
