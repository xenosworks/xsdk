#!/usr/bin/env python3
"""Parts stored into a local vector before any whole value (xsdk:src/xsc_unroll.c, zero_vector).

vk_skia_blur1d.frag.spv is the fragment shader Skia's Ganesh made on Vulkan for a 1D Gaussian blur pass (Skia 119's
SkSL to SPIR-V, the kernel's taps written out for xsdk): each tap's texture effect clamps its coordinate into a local
declared without a value, `float2 clampedCoord; clampedCoord.x = clamp(...); clampedCoord.y = ...;`, and xost refused
the first part stored ("part of %N stored before the whole of it"). The local now starts as zeros, and the shader
compiles.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc import native  # noqa: E402
from test_local_stores import module  # noqa: E402

NAME = "vk_skia_blur1d.frag"


def main():
    blob = module(NAME).blob
    try:
        native.compile_spirv(blob, XSDK_REGISTERS.pixel, XSDK_REGISTERS.vertex, True)
    except Exception as e:  # noqa: BLE001
        print(f"  FAIL {NAME}: {e}")
        raise SystemExit("FAILED")
    print(f"  PASS {NAME}: compiles")
    print("OK")


if __name__ == "__main__":
    main()
