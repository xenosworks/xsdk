#!/usr/bin/env python3
"""fma() is the GPU's multiply-add (xsdk:src/xsc_lower_glsl.c, GLSL.std.450 Fma, #50).

Skia's Ganesh uses fma in some fragment shaders on Vulkan (an Avalonia scene's turning squares made one), and xost
refused them. vk_fma.frag.spv is that call alone, built here word by word (no GLSL compiler needed): three vec4
inputs at locations 0 to 2, and o_color = fma(a, b, c). The simulator must give a * b + c.
"""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc import spirv  # noqa: E402
from xsc.lower import lower_ex  # noqa: E402
from test_local_stores import check  # noqa: E402

TD = ROOT / "xsc" / "testdata"
NAME = "vk_fma.frag"


def words(op, *operands):
    return [(len(operands) + 1) << 16 | op, *operands]


def string(text):
    data = text.encode() + b"\0"
    data += b"\0" * (-len(data) % 4)
    return list(struct.unpack(f"<{len(data) // 4}I", data))


def build():
    """#version 450; layout(location = 0..2) in vec4 a, b, c; layout(location = 0) out vec4 o; o = fma(a, b, c);"""
    glsl, main, void, fn, f32, v4, pin, pout, a, b, c, out, label, la, lb, lc, r = range(1, 18)
    body = []
    body += words(17, 1)  # OpCapability Shader
    body += words(11, glsl, *string("GLSL.std.450"))  # OpExtInstImport
    body += words(14, 0, 1)  # OpMemoryModel Logical GLSL450
    body += words(15, 4, main, *string("main"), a, b, c, out)  # OpEntryPoint Fragment
    body += words(16, main, 7)  # OpExecutionMode OriginUpperLeft
    for var, location in ((a, 0), (b, 1), (c, 2), (out, 0)):
        body += words(71, var, 30, location)  # OpDecorate Location
    body += words(19, void)
    body += words(33, fn, void)
    body += words(22, f32, 32)
    body += words(23, v4, f32, 4)
    body += words(32, pin, 1, v4)  # Input
    body += words(32, pout, 3, v4)  # Output
    for var in (a, b, c):
        body += words(59, pin, var, 1)
    body += words(59, pout, out, 3)
    body += words(54, void, main, 0, fn)  # OpFunction
    body += words(248, label)
    body += words(61, v4, la, a)
    body += words(61, v4, lb, b)
    body += words(61, v4, lc, c)
    body += words(12, v4, r, glsl, 50, la, lb, lc)  # OpExtInst Fma
    body += words(62, out, r)
    body += words(253)
    body += words(56)
    header = [0x07230203, 0x00010000, 0, 18, 0]
    return struct.pack(f"<{len(header) + len(body)}I", *header, *body)


def main():
    blob = build()
    path = TD / f"{NAME}.spv"
    if not path.exists() or path.read_bytes() != blob:
        path.write_bytes(blob)
    code, manifest = lower_ex(spirv.Module.parse(blob), XSDK_REGISTERS)
    constants = {reg: list(v) for reg, v in manifest if isinstance(reg, int)}
    for a, b, c in (([1.0, 2.0, 3.0, 4.0], [0.5, 0.25, -1.0, 2.0], [0.0, 1.0, 1.0, -8.0]),
                    ([-1.5, 0.0, 10.0, 0.125], [2.0, 7.0, 0.1, 8.0], [0.5, -2.0, 0.0, 0.0])):
        got = simulate.run(code, registers={0: a, 1: b, 2: c}, constants=constants).exports[0]
        check(f"{NAME}, fma({a}, {b}, {c})", got, [x * y + z for x, y, z in zip(a, b, c)])
    print("OK")


if __name__ == "__main__":
    main()
