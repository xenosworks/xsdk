#include "tests.h"

#include <altivec.h>
#include <string.h>

static bool words_are(const void *words, uint32_t x, uint32_t y, uint32_t z, uint32_t w)
{
	const uint32_t expected[4] = { x, y, z, w };
	return memcmp(words, expected, sizeof expected) == 0;
}

static bool vector_is(vector float value, float x, float y, float z, float w)
{
	const float expected[4] = { x, y, z, w };
	return memcmp(&value, expected, sizeof expected) == 0;
}

// Read from here, or GCC works the checks out itself.
static volatile vector float numbers = { 1, 2, 3, 4 };
static volatile vector unsigned short shorts = { 1, 2, 3, 4, 5, 6, 7, 8 };
static volatile vector unsigned char bytes = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };

static void test_lanes(void)
{
	check("vector lanes: float to all", vector_is(lane_check_float(numbers), 2, 2, 2, 2));
	const vector unsigned short all_shorts = lane_check_short(shorts);
	check("vector lanes: short to all", words_are(&all_shorts, 0x60006, 0x60006, 0x60006, 0x60006));
	const vector unsigned char all_bytes = lane_check_byte(bytes);
	check("vector lanes: byte to all", words_are(&all_bytes, 0x0A0A0A0A, 0x0A0A0A0A, 0x0A0A0A0A, 0x0A0A0A0A));
	check("vector lanes: rotated", vector_is(lane_check_rotate(numbers), 2, 3, 4, 1));

	float memory[8] __attribute__((aligned(16))) = { 10, 11, 12, 13, 14, 15, 16, 17 };
	bool loads = true;
	bool stores = true;
	for (int i = 0; i < 8; i++) {
		const float value = 10.0f + (float)i;
		loads = loads && vector_is(lane_check_load(&memory[i]), value, value, value, value);
	}
	for (int i = 0; i < 8; i++) {
		lane_check_store(numbers, &memory[i]);
		stores = stores && memory[i] == 3 && (i == 7 || memory[i + 1] == 11.0f + (float)i);
	}
	check("vector lanes: float in memory to all, at each word of a vector", loads);
	check("vector lanes: lane to memory, at each word of a vector", stores);
}

void test_vector(void)
{
	test_lanes();
}
