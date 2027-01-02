#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "tests.h"
#include "texel_shaders.h"
#include "texture_shaders.h"
#include "xsdk/kernel.h"
#include "xsdk/shader.h"

// Each call here patches a shader's first fetch and is refused for a later one. The GPU runs the microcode in place, so
// a refused call must leave every dword as it was.

enum {
	MAX_DWORDS = 128,
	STRIDE_BYTES = 24,
	UNEVEN_STRIDE_BYTES = 6,
	// texel_own_shader's last texture fetch in the container, given the next slot after the others'.
	LAST_FETCH_DWORD = 65,
	NEXT_SLOT = 1 << 20,
	LAST_SLOT = 31,
};

static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 16 },
};
// The first input 4 bytes on, the second on a stream of its own.
static const XsdkVertexElement moved_layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 4 },
	{ .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .stream = 1, .offset_bytes = 0 },
};

static uint32_t kept[MAX_DWORDS];

static bool keep(const XsdkShader *shader)
{
	if (shader->dword_count > MAX_DWORDS)
		return false;
	for (uint32_t i = 0; i < shader->dword_count; i++)
		kept[i] = shader->microcode[i];
	return true;
}

static bool as_kept(const XsdkShader *shader)
{
	for (uint32_t i = 0; i < shader->dword_count; i++) {
		if (shader->microcode[i] != kept[i])
			return false;
	}
	return true;
}

static void test_layouts(void)
{
	XsdkShader vertex = { .microcode = NULL };
	const uint32_t strides[2] = { STRIDE_BYTES, STRIDE_BYTES };
	const bool ready = NT_SUCCESS(xsdk_shader_load(&vertex, texture_vertex_shader, sizeof texture_vertex_shader)) &&
		NT_SUCCESS(xsdk_shader_set_vertex_layout(&vertex, layout, 2, strides)) && keep(&vertex);
	check("rejected patches: a shader of two inputs loads and takes a layout", ready);
	if (!ready)
		return;
	const bool lacking = !NT_SUCCESS(xsdk_shader_set_vertex_layout(&vertex, moved_layout, 1, strides));
	check("rejected patches: a layout that lacks the second input changes nothing", lacking && as_kept(&vertex));
	const uint32_t uneven[2] = { STRIDE_BYTES, UNEVEN_STRIDE_BYTES };
	const bool refused = !NT_SUCCESS(xsdk_shader_set_vertex_layout(&vertex, moved_layout, 2, uneven));
	check("rejected patches: a bad stride for the second input changes nothing", refused && as_kept(&vertex));
	const bool taken = NT_SUCCESS(xsdk_shader_set_vertex_layout(&vertex, moved_layout, 2, strides));
	check("rejected patches: a good layout after them is taken", taken && !as_kept(&vertex));
	xsdk_shader_free(&vertex);
}

static void test_textures(void)
{
	static uint32_t container[sizeof texel_own_shader / 4];
	memcpy(container, texel_own_shader, sizeof container);
	container[LAST_FETCH_DWORD] += NEXT_SLOT;
	XsdkShader pixel = { .microcode = NULL };
	const bool ready = NT_SUCCESS(xsdk_shader_load(&pixel, container, sizeof container)) && keep(&pixel);
	check("rejected patches: a shader of two textures loads", ready);
	if (!ready)
		return;
	const bool refused = !NT_SUCCESS(xsdk_shader_move_textures(&pixel, LAST_SLOT));
	check("rejected patches: a move of the second texture past the slots changes nothing", refused && as_kept(&pixel));
	const bool taken = NT_SUCCESS(xsdk_shader_move_textures(&pixel, LAST_SLOT - 1));
	check("rejected patches: a move that fits after it is taken", taken && !as_kept(&pixel));
	xsdk_shader_free(&pixel);
}

void test_rejected_patches(void)
{
	test_layouts();
	test_textures();
}
