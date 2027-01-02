#!/usr/bin/env python3
"""A pixel shader's flat inputs are marked in their interpolators' records, bit 30, which xsdk_shader_load reads
(xsdk:src/xsc_program.c, xsdk_xsc_program_input; xsdk:src/shader.c). The word was dropped, so the GPU blended them
between the corners as it does the rest.

Each shader is compiled with the optimiser off and on, and again with its Flat decorations taken out: that marks
nothing, and the marks are all that differ. Arrays, matrices, blocks and structs between stages mark each interpolator
they take, a block's member its own alone. HLSL's are nointerpolation and, by glslang, every int.
"""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xsc.native as native  # noqa: E402
from test_damaged_spirv import HEADER_WORDS, words_of  # noqa: E402
from test_scalar_lanes import finish  # noqa: E402

OP_DECORATE = 71
OP_MEMBER_DECORATE = 72
FLAT = 14
FLAT_RECORD = 1 << 30
# The interpolators marked, of those each shader takes.
SHADERS = {
    "vk_flat.frag": ({1}, 2),
    "vk_flat_none.frag": (set(), 2),
    "vk_flat.vert": (set(), 2),
    "vk_flat_gap.frag": ({4}, 5),
    "vk_flat_kinds.frag": ({0, 2, 3, 5, 7, 8, 11, 12}, 14),
    "hlsl/flat_ps.hlsl": ({1, 2, 4, 5}, 7),
}


def without_flat(words):
    kept, at = words[:HEADER_WORDS], HEADER_WORDS
    while at < len(words):
        opcode, count = words[at] & 0xFFFF, words[at] >> 16
        flat = (opcode == OP_DECORATE and words[at + 2] == FLAT) or (
            opcode == OP_MEMBER_DECORATE and words[at + 3] == FLAT)
        if not flat:
            kept += words[at:at + count]
        at += count
    return kept


def compiled(words, optimize):
    return native.compile_spirv(struct.pack(f"<{len(words)}I", *words), 64, 64, optimize=optimize)


def marks(container):
    records, _ = native.records(container)
    return {record >> 8 & 0xF for record in records if record & FLAT_RECORD}, len(records)


def check(name, want, optimize):
    words = words_of(name)
    container, needs, resources = compiled(words, optimize)
    bare, bare_needs, bare_resources = compiled(without_flat(words), optimize)
    pairs = zip(struct.unpack(f">{len(container) // 4}I", container), struct.unpack(f">{len(bare) // 4}I", bare))
    changed = [a ^ b for a, b in pairs if a != b]
    ok = marks(container) == want and marks(bare) == (set(), want[1])
    ok = ok and len(container) == len(bare) and changed == [FLAT_RECORD] * len(want[0])
    ok = ok and (needs, resources) == (bare_needs, bare_resources)
    print(f"  {'PASS' if ok else 'FAIL'} {name}, optimiser {'on' if optimize else 'off'}: flat {marks(container)}")
    return ok


def main():
    finish([check(name, want, optimize) for name, want in SHADERS.items() for optimize in (False, True)])


if __name__ == "__main__":
    main()
