#!/usr/bin/env python3
"""tan of a vector is each lane's own (xsdk:src/xsc_lower_glsl.c, vector_tangent). It took its argument for a scalar, so
tan(vec4) gave x's tangent in every lane and tan(vec2) of an input was refused.

vk_vector_tan.frag takes it of a vec4 and a float, and vk_vector_tan_parts.frag of a vec2 and a vec3, on
xdis/simulate.py, the optimiser off and on, at angles either side of 0 and past pi.
"""
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import check_all, finish  # noqa: E402

INPUTS = ([0.5, -0.75, 1.25, 4.0], [-1.0, 7.0, -10.0, 0.0])
# The angle is brought into -pi to pi in floats first.
TOLERANCE = 2e-5


def main():
    whole, parts = [], []
    for u in INPUTS:
        x, y, z, w = (math.tan(c) for c in u)
        whole.append(([u], {0: [x, y, z, w], 1: [x] * 4}))
        parts.append(([u], {0: [x, y, w, z], 1: [w, z, y, 1.0]}))
    finish([check_all("vk_vector_tan.frag", whole, tolerance=TOLERANCE),
            check_all("vk_vector_tan_parts.frag", parts, tolerance=TOLERANCE)])


if __name__ == "__main__":
    main()
