#include "tests.h"

#include <altivec.h>

// Lanes GCC must move without the stack; the Makefile checks it with the configured toolchain, and test_vector runs it.
vector float lane_check_float(vector float value)
{
	return vec_splat(value, 1);
}

vector unsigned short lane_check_short(vector unsigned short value)
{
	return vec_splat(value, 5);
}

vector unsigned char lane_check_byte(vector unsigned char value)
{
	return vec_splat(value, 9);
}

vector float lane_check_load(const float *value)
{
	return vec_splats(*value);
}

void lane_check_store(vector float value, float *lane)
{
	*lane = vec_extract(value, 2);
}

vector float lane_check_rotate(vector float value)
{
	return __builtin_shuffle(value, (vector int){ 1, 2, 3, 0 });
}
