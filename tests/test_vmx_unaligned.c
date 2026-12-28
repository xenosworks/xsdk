#include <altivec.h>
#include <stdint.h>
#include <string.h>

#include "tests.h"

// stvlx, stvrx, lvlx and lvrx at every byte offset. GCC took each store for one of the 16 bytes at its address, so it
// dropped an stvrx before a store there and a store before an stvlx there (tools/toolchain/gcc-xsdk.patch, altivec.md).

typedef __vector unsigned char Bytes;

enum {
	EDGE_BYTES = 16,
	AREA_BYTES = EDGE_BYTES + 16 + 32 + EDGE_BYTES,
	FILL = 0x5A,
	MARK = 0xC3,
};

// stvlx writes from its address up to the next multiple of 16, and stvrx from the multiple of 16 below its address up
// to it; lvlx and lvrx read the same bytes (IBM, Vector/SIMD Multimedia Extension Technology PEM, version 2.06c).
__attribute__((noipa)) static void store_two(uint8_t *p, Bytes first, Bytes second)
{
	vec_stvlx(first, 0, p);
	vec_stvrx(first, 16, p);
	vec_stvlx(second, 0, p + 16);
	vec_stvrx(second, 16, p + 16);
}

__attribute__((noipa)) static void store_left_after_byte(uint8_t *p, Bytes value)
{
	p[15] = MARK;
	vec_stvlx(value, 0, p);
}

__attribute__((noipa)) static void store_right_after_byte(uint8_t *p, Bytes value)
{
	p[16] = MARK;
	vec_stvrx(value, 16, p);
}

__attribute__((noipa)) static Bytes load_after_byte(uint8_t *p)
{
	p[15] = MARK;
	return vec_or(vec_lvlx(0, p), vec_lvrx(16, p));
}

void test_vmx_unaligned(void)
{
	uint8_t first[16] __attribute__((aligned(16)));
	uint8_t second[16] __attribute__((aligned(16)));
	for (unsigned i = 0; i < 16; i++) {
		first[i] = (uint8_t)(0x10 + i);
		second[i] = (uint8_t)(0x20 + i);
	}
	bool two = true;
	bool left = true;
	bool right = true;
	bool load = true;
	for (unsigned offset = 0; offset < 16; offset++) {
		uint8_t area[AREA_BYTES] __attribute__((aligned(16)));
		uint8_t expected[AREA_BYTES];
		uint8_t *const p = area + EDGE_BYTES + offset;
		uint8_t *const expected_p = expected + EDGE_BYTES + offset;

		memset(area, FILL, sizeof area);
		memset(expected, FILL, sizeof expected);
		store_two(p, vec_ld(0, first), vec_ld(0, second));
		memcpy(expected_p, first, 16);
		memcpy(expected_p + 16, second, 16);
		two &= memcmp(area, expected, sizeof area) == 0;

		memset(area, FILL, sizeof area);
		memset(expected, FILL, sizeof expected);
		store_left_after_byte(p, vec_ld(0, first));
		expected_p[15] = MARK;
		memcpy(expected_p, first, 16 - offset);
		left &= memcmp(area, expected, sizeof area) == 0;

		memset(area, FILL, sizeof area);
		memset(expected, FILL, sizeof expected);
		store_right_after_byte(p, vec_ld(0, first));
		expected_p[16] = MARK;
		memcpy(expected_p + 16 - offset, first + 16 - offset, offset);
		right &= memcmp(area, expected, sizeof area) == 0;

		uint8_t loaded[16] __attribute__((aligned(16)));
		memcpy(p, second, 16);
		vec_st(load_after_byte(p), 0, loaded);
		load &= memcmp(loaded, second, 15) == 0 && loaded[15] == MARK;
	}
	check("vmx: two 16-byte stores by stvlx and stvrx write their 32 bytes and no other, at every offset", two);
	check("vmx: an stvlx after a byte's store keeps the byte it doesn't reach, at every offset", left);
	check("vmx: an stvrx after a byte's store at its address keeps the byte, at every offset", right);
	check("vmx: lvlx and lvrx load a byte stored just before them, at every offset", load);
}
