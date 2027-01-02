#!/usr/bin/env python3
"""atan of any float, not only from -1 to 1 (xsdk:src/xsc_lower_glsl.c, atan_reg). Its polynomial holds only that far
and was used for any x: atan(4.0) gave 4234. Past 1 it's now pi/2 with x's sign less atan(1/x).

vk_atan_range.frag takes it of a vec4, a vec2 and floats on xdis/simulate.py, the optimiser off and on, within 2e-5 of
the true value; the polynomial's own error is 1.2e-5.
"""
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import check_all, finish  # noqa: E402

VALUES = (0.0, 1e-3, 0.5, 0.999, 1.0, 1.001, 1.5, 2.0, 4.0, 10.0, 1e3, 1e6)
TOLERANCE = 2e-5


def main():
    lanes = [s * v for v in VALUES for s in (1.0, -1.0)]
    cases = []
    for i in range(len(lanes)):
        u = [lanes[(i + k) % len(lanes)] for k in (0, 5, 10, 15)]
        x, y, z, w = (math.atan(c) for c in u)
        cases.append(([u], {0: [x, y, z, w], 1: [x] * 4, 2: [y, z, math.atan(2.0 * u[3]), 1.0]}))
    finish([check_all("vk_atan_range.frag", cases, tolerance=TOLERANCE)])


if __name__ == "__main__":
    main()
