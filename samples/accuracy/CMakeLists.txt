# The GPU fixes' before and after titles: each builds as <demo>_<DEMO_BUILD>.xex. build.sh runs this twice, against the
# SDK as it was and as it is.
cmake_minimum_required(VERSION 3.25)
project(accuracy C)

set(DEMO_BUILD "after" CACHE STRING "before, a red strip, or after, a green one: which SDK this is built against")
set(DEMO_STRIP_before "{ 0.9f, 0.1f, 0.1f, 1.0f }")
set(DEMO_STRIP_after "{ 0.1f, 0.8f, 0.2f, 1.0f }")

# A dark red or green behind the picture.
set(DEMO_CLEAR_before 0xFF300808)
set(DEMO_CLEAR_after 0xFF083010)

function(add_title target name source says)
	add_executable(${target} demo.c ${source})
	set_target_properties(${target} PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
	target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
	target_compile_definitions(${target} PRIVATE "DEMO_NAME=\"${name}\""
		"DEMO_SHADERS=\"${target}_shaders.h\"" "DEMO_STRIP=${DEMO_STRIP_${DEMO_BUILD}}"
		"DEMO_CLEAR_ARGB=${DEMO_CLEAR_${DEMO_BUILD}}" "DEMO_SAYS=\"${says}\"")
	xsdk_add_shaders(${target} ${ARGN})
	xsdk_add_xex(${target} NAME "${name}")
endfunction()

function(add_demo name source says)
	add_title(${name}_${DEMO_BUILD} "${name} ${DEMO_BUILD}" ${source} "${says}" ${ARGN})
endfunction()

# A demo's GLSL twice, as shape.<stage> with what was fixed and as expected.<stage> without it.
function(configure_pair out name stage)
	set(EXPECTED 0)
	configure_file(shaders/${name}.${stage}.in ${name}/shape.${stage} @ONLY)
	set(EXPECTED 1)
	configure_file(shaders/${name}.${stage}.in ${name}/expected.${stage} @ONLY)
	set(${out} "${CMAKE_CURRENT_BINARY_DIR}/${name}/shape.${stage}"
		"${CMAKE_CURRENT_BINARY_DIR}/${name}/expected.${stage}" PARENT_SCOPE)
endfunction()

set(HALVES "the left half uses what was fixed, the right half does without it")
foreach(name pow length reflect select branch second channel integer vectors locals cutout divide tan atan round)
	configure_pair(pixel ${name} frag)
	add_demo(${name} shape.c "${HALVES}" shaders/strip.vert shaders/place.vert shaders/flat.frag ${pixel})
endforeach()

configure_pair(vertex stages vert)
configure_pair(pixel stages frag)
add_demo(stages shape.c "${HALVES}" shaders/place.vert shaders/flat.frag ${vertex} ${pixel})
target_compile_definitions(stages_${DEMO_BUILD} PRIVATE DEMO_OWN_VERTEX)

# The SDK before the fixes refuses this one's shape.frag, so its left half is left empty.
configure_pair(pixel parts frag)
if(DEMO_BUILD STREQUAL "before")
	list(POP_FRONT pixel)
	set(HALVES "the compiler refused the left half's shader, which is left empty")
endif()
add_demo(parts shape.c "${HALVES}" shaders/strip.vert shaders/place.vert shaders/flat.frag ${pixel})
if(DEMO_BUILD STREQUAL "before")
	target_compile_definitions(parts_before PRIVATE DEMO_REFUSED)
endif()

configure_pair(vertex points vert)
add_demo(points points.c "points of the same sizes in both halves, the left half's shader with an if/else"
	shaders/place.vert shaders/flat.frag ${vertex})
add_demo(rejected rejected.c "a triangle in each half, the left one's shader refused a layout every other second"
	shaders/place.vert shaders/flat.frag)
add_demo(stale_vertex stale_vertex.c "two triangles in each half, the left half's from one shader patched between them"
	shaders/place.vert shaders/flat.frag)
add_demo(stale_recorded stale_vertex.c "two triangles in each half, the left half's runs of one recording"
	shaders/place.vert shaders/flat.frag)
target_compile_definitions(stale_recorded_${DEMO_BUILD} PRIVATE DEMO_RECORDED)
add_demo(stale_pixel stale_pixel.c "three squares in each half, the left half's from shaders loaded in one place"
	shaders/slide.vert shaders/flat.frag shaders/red.frag shaders/green.frag shaders/blue.frag)
add_demo(flat flat.c "a ball of flat faces in each half, the left half's colours at each face's first corner alone"
	shaders/place.vert shaders/facet.frag shaders/flat.frag)

# The GPU can't do what this one asks for, before or after, so it's built once.
if(DEMO_BUILD STREQUAL "after")
	add_title(two_colours two_colours two_colours.c "glass over stripes, by each of the GPU's 32 blend codes"
		shaders/place.vert shaders/stripes.frag shaders/glass.frag)
	target_compile_definitions(two_colours PRIVATE DEMO_ENDS)
endif()
