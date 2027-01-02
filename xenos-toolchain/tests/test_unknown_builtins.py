#!/usr/bin/env python3
"""A built-in xost doesn't lower is refused by name where the shader loads or stores it (xsdk:src/xsc_resolve.c,
xsdk_xsc_check_builtins). A store to one was dropped, and a pixel shader's load of one read an interpolator. A module
for another stage than the two xost compiles is refused too: a geometry shader compiled as a pixel shader.

Each built-in is one of five shaders' with its number changed (SPIR-V 1.0, section 3.21, and the extensions'). The ones
xost knows still compile, and so does a gl_PerVertex with a member it doesn't, as long as no one touches it.
"""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xsc.native as native  # noqa: E402
from test_damaged_spirv import instructions, words_of  # noqa: E402
from test_scalar_lanes import finish  # noqa: E402

OP_ENTRY_POINT = 15
OP_DECORATE = 71
OP_MEMBER_DECORATE = 72
BUILTIN = 11
GEOMETRY = 3
POSITION, CULL_DISTANCE, SAMPLE_ID, SAMPLE_MASK, LAYER, VERTEX_INDEX = 0, 4, 18, 20, 9, 42

PIXEL_IN = {3: "gl_ClipDistance", CULL_DISTANCE: "gl_CullDistance", 7: "gl_PrimitiveID", LAYER: "gl_Layer",
            10: "gl_ViewportIndex", SAMPLE_ID: "gl_SampleID", 19: "gl_SamplePosition", SAMPLE_MASK: "gl_SampleMaskIn",
            23: "gl_HelperInvocation", 4440: "gl_ViewIndex", 5286: "gl_BaryCoordEXT", 9999: "BuiltIn 9999"}
PIXEL_OUT = {SAMPLE_MASK: "gl_SampleMask", 5014: "gl_FragStencilRefARB"}
VERTEX_IN = {5: "gl_VertexID", 6: "gl_InstanceID", 4424: "gl_BaseVertexARB", 4425: "gl_BaseInstanceARB",
             4426: "gl_DrawIDARB", 4440: "gl_ViewIndex"}
VERTEX_OUT = {LAYER: "gl_Layer", 10: "gl_ViewportIndex", 7: "gl_PrimitiveID"}


def compiled(words):
    """What the compiler says of the shader, None for no error, the optimiser off and on alike."""
    said = []
    for optimize in (False, True):
        try:
            native.compile_spirv(struct.pack(f"<{len(words)}I", *words), 64, 64, optimize=optimize)
            said.append(None)
        except native.CompileError as error:
            said.append(str(error))
    if said[0] != said[1]:
        raise SystemExit(f"FAILED: the optimiser changes the error: {said}")
    return said[0]


def renumbered(name, old, new):
    words = words_of(name)
    for at in instructions(words, OP_DECORATE):
        if words[at + 2:at + 4] == [BUILTIN, old]:
            words[at + 3] = new
            return words
    raise SystemExit(f"FAILED: {name} has no BuiltIn {old}")


def report(label, error, reason):
    """Whether the error is what's wanted: one with reason in it, or none for no reason."""
    ok = (reason in error) if error and reason else error == reason
    print(f"  {'PASS' if ok else 'FAIL'} {label}: {error or 'compiled'}")
    return ok


def main():
    results = []
    for name, old, wanted in (("vk_builtin_read.frag", SAMPLE_ID, PIXEL_IN),
                              ("vk_builtin_write.frag", SAMPLE_MASK, PIXEL_OUT),
                              ("vk_builtin_if.frag", SAMPLE_MASK, PIXEL_OUT),
                              ("vk_builtin_read.vert", VERTEX_INDEX, VERTEX_IN),
                              ("vk_builtin_write.vert", LAYER, VERTEX_OUT)):
        results += [report(name, compiled(renumbered(name, old, new)), f"{glsl}: a built-in xost doesn't")
                    for new, glsl in wanted.items()]

    results.append(report("vk_builtin_read.vert, gl_VertexIndex", compiled(words_of("vk_builtin_read.vert")), None))
    words = words_of("vk_local_aggregate.vert")
    members = [at for at in instructions(words, OP_MEMBER_DECORATE) if words[at + 3] == BUILTIN]
    for at in members:
        if words[at + 4] != POSITION:
            words[at + 4] = LAYER
    results.append(len(members) > 1
                   and report("vk_local_aggregate.vert, a gl_Layer no one writes", compiled(words), None))
    words = words_of("vk_builtin_write.frag")
    words[next(instructions(words, OP_ENTRY_POINT)) + 1] = GEOMETRY
    results.append(report("a geometry shader", compiled(words), "neither a vertex shader's nor a pixel shader's"))
    finish(results)


if __name__ == "__main__":
    main()
