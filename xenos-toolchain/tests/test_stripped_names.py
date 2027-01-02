#!/usr/bin/env python3
"""An element past the first of an HLSL array between stages is refused with its name or without
(xsdk:src/xsc_resolve.c, later_element and may_be_later). glslang makes each element a variable with the array's
semantic, drops the ones a shader doesn't read, and says which one is left in its name alone, i.t[1]; with the names
stripped, i.t[1] was i.t[0], and with them so was i.a[1].y, an array of structs'.

Nothing else in the SPIR-V says which element it is, but glslang numbers the locations in turn, the dropped ones too: a
variable is no later element where another semantic holds each location below its own. So a stripped shader that reads
each of its inputs compiles, to the bytes it has with its names, and one with an input nobody reads below another is
refused, as that may be an element.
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

OP_NAME = 5
OP_MEMBER_NAME = 6
SAME = ("names_ps", "names_vs")
UNREAD = "names_unread_ps"
REFUSED = ("refused_element_ps", "refused_element_after_ps", "refused_element_matrix_ps", "refused_element_struct_ps",
           "refused_element_vs", "refused_array_ps")


def stripped(words):
    kept, at = words[:HEADER_WORDS], HEADER_WORDS
    while at < len(words):
        count = words[at] >> 16
        if words[at] & 0xFFFF not in (OP_NAME, OP_MEMBER_NAME):
            kept += words[at:at + count]
        at += count
    return kept


def compiled(words, optimize):
    """The container, or the error."""
    try:
        return native.compile_spirv(struct.pack(f"<{len(words)}I", *words), 64, 64, optimize=optimize)[0]
    except native.CompileError as error:
        return str(error)


def report(label, ok, said):
    said = "compiled" if isinstance(said, bytes) else said
    print(f"  {'PASS' if ok else 'FAIL'} {label}: {said}")
    return ok


def main():
    results = []
    for optimize in (False, True):
        for name in SAME:
            words = words_of(f"hlsl/{name}.hlsl")
            named, bare = compiled(words, optimize), compiled(stripped(words), optimize)
            results.append(report(f"{name}, stripped the same", isinstance(named, bytes) and named == bare, bare))
        for name in (UNREAD,) + REFUSED:
            words = words_of(f"hlsl/{name}.hlsl")
            named, bare = compiled(words, optimize), compiled(stripped(words), optimize)
            results.append(report(f"{name}, named", isinstance(named, bytes) == (name == UNREAD), named))
            results.append(report(f"{name}, stripped", isinstance(bare, str), bare))
    finish(results)


if __name__ == "__main__":
    main()
