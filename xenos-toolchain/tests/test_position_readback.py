#!/usr/bin/env python3
"""gl_Position stored and read back before the next store (xsdk:src/xsc_lower_vertex.c, read_back_position).

vk_skia_rtadjust.vert.spv is the vertex shader Skia's Ganesh made on Vulkan for a filled rectangle (Skia 119's SkSL to
SPIR-V): it stores the device position in sk_Position, then SkSL's appended fix-up reads sk_Position back through the
per-vertex block four times and stores sk_Position = float4(pos.xy * sk_RTAdjust.xz + pos.ww * sk_RTAdjust.yw, 0, pos.w).
Each load reads the store before it in the same block, so the shader compiles; without that, xost refused it
("cannot resolve scalar").
"""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

import xsc.native as native  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402

spirv = (ROOT / "xsc" / "testdata" / "vk_skia_rtadjust.vert.spv").read_bytes()
try:
    result = native.compile_spirv(spirv, XSDK_REGISTERS.pixel, XSDK_REGISTERS.vertex, optimize=True)
except native.CompileError as error:
    print(f"FAIL vk_skia_rtadjust.vert: {native.STATUS_NAMES[error.status]}: {error}")
    sys.exit(1)
print("PASS vk_skia_rtadjust.vert compiles with gl_Position read back")
