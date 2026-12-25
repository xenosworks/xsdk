#include "tests.h"

#include <altivec.h>
#include <string.h>

#include "xsdk/vmx128.h"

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
static volatile vector float others = { 5, 6, 7, 8 };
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

static void test_vmx128_functions(void)
{
	const vector float a = numbers;
	const vector float b = others;
	check("VMX128: 3-lane dot product", vector_is(xsdk_vmsum3fp(a, b), 38, 38, 38, 38));
	check("VMX128: 4-lane dot product", vector_is(xsdk_vmsum4fp(a, b), 70, 70, 70, 70));
	check("VMX128: multiply", vector_is(xsdk_vmulfp(a, b), 5, 12, 21, 32));
	check("VMX128: words permuted", vector_is(xsdk_vpermwi(a, 3, 0, 0, 2), 4, 1, 1, 3));
	check("VMX128: words turned and inserted", vector_is(xsdk_vrlimi(a, b, 3, 2), 1, 2, 5, 6));

	const vector unsigned int kept = { 1, 2, 3, 4 };
	const vector float halves = { 1, -2, 0.5f, 65504 };
	const vector unsigned int two = xsdk_vpkd3d_32(kept, halves, XSDK_PACK_FLOAT16_2, 0);
	check("VMX128: two half floats packed", words_are(&two, 1, 2, 3, 0x3C00C000));
	const vector unsigned int moved = xsdk_vpkd3d_32(kept, halves, XSDK_PACK_FLOAT16_2, 2);
	check("VMX128: two half floats packed to word 1", words_are(&moved, 1, 0x3C00C000, 3, 4));
	const vector unsigned int four = xsdk_vpkd3d_64(kept, halves, XSDK_PACK_FLOAT16_4, 0);
	check("VMX128: four half floats packed", words_are(&four, 1, 2, 0x3C00C000, 0x38007BFF));
	check("VMX128: two half floats unpacked", vector_is(xsdk_vupkd3d(two, XSDK_PACK_FLOAT16_2), 1, -2, 0, 1));
	check("VMX128: four half floats unpacked", vector_is(xsdk_vupkd3d(four, XSDK_PACK_FLOAT16_4), 1, -2, 0.5f, 65504));
	const vector unsigned int colour = { 0, 0, 0, 0x44112233 };
	const vector float channels = xsdk_vupkd3d(colour, XSDK_PACK_D3DCOLOR);
	check("VMX128: a colour unpacked", words_are(&channels, 0x3F800011, 0x3F800022, 0x3F800033, 0x3F800044));
}

static void test_vmx128_registers(void)
{
	const vector float a = numbers;
	const vector float b = others;
	vector float sum;
	vector float saved[2];
	// v32 to v63 are free; v95 and v127 are the caller's.
	__asm__(
		"stvx128 95,0,%3\n\t"
		"stvx128 127,%4,%3\n\t"
		"lvx128 40,0,%1\n\t"
		"lvx128 95,0,%2\n\t"
		"vor128 127,40,40\n\t"
		"vmaddfp128 127,40,95,127\n\t"
		"vaddfp128 63,127,95\n\t"
		"stvx128 63,0,%0\n\t"
		"lvx128 95,0,%3\n\t"
		"lvx128 127,%4,%3"
		:
		: "b"(&sum), "b"(&a), "b"(&b), "b"(saved), "b"(16)
		: "memory");
	check("VMX128: registers above v31", vector_is(sum, 11, 20, 31, 44));
}

void test_vector(void)
{
	test_lanes();
	test_vmx128_functions();
	test_vmx128_registers();
}
