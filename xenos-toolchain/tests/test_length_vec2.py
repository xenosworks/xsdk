#!/usr/bin/env python3
"""length() of a vec2 takes the two components alone (xsdk:src/xsc_lower.c, xsdk_xsc_dotself).

vk_skia_circle.frag.spv is the fragment shader Skia's Ganesh made on Vulkan for an antialiased circle (Skia 119's SkSL
to SPIR-V): d = length(circleEdge.xy), its coverage saturate(circleEdge.z * (1 - d)), circleEdge an interpolator whose
z is the circle's radius in pixels. xost took a vec2's length, distance and normalize with a dp4 of the whole
register, adding z and w: d came out about the radius, and Skia's circles and rounded rectangles drew nothing on the
console. The simulator must give the coverage the GLSL does, the colour times it.
"""
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import lower_ex  # noqa: E402
from test_local_stores import check, module  # noqa: E402

NAME = "vk_skia_circle.frag"
COLOR = [0.25, 0.5, 1.0, 1.0]


def main():
    blob, manifest = lower_ex(module(NAME), XSDK_REGISTERS)
    constants = {r: list(v) for r, v in manifest if isinstance(r, int)}
    for edge in ([0.5, 0.0, 10.0, 7.0], [0.6, -0.7, 10.0, 7.0], [0.99, 0.0, 10.0, 7.0], [3.0, 4.0, 10.0, 7.0]):
        d = math.hypot(edge[0], edge[1])
        coverage = min(max(edge[2] * (1.0 - d), 0.0), 1.0)
        got = simulate.run(blob, registers={0: edge, 1: COLOR}, constants=constants).exports[0]
        check(f"{NAME}, edge {edge}", got, [c * coverage for c in COLOR])
    print("OK")


if __name__ == "__main__":
    main()
