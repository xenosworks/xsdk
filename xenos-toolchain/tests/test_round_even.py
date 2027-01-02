#!/usr/bin/env python3
"""roundEven takes a half to the nearest even whole (xsdk:src/xsc_lower_glsl.c, round_half_even). It shared round's
floor(x + 0.5), which gave 3 for 2.5 and 1 for 0.5. round, GLSL's and HLSL's, may take a half either way in GLSL and
keeps the shorter form.

vk_round_even.frag rounds halves, the floats beside them and large values on xdis/simulate.py, the optimiser off and on.
"""
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import check_all, finish  # noqa: E402

HALVES = [n + 0.5 for n in range(-5, 5)]
# The floats either side of a half, wholes, and where a float's spacing is a half and 1.
OTHERS = [0.49999997, -0.49999997, 0.50000006, 1.4999999, 2.5000002, -2.4999998, 0.0, 1.0, -3.0, 7.25, -7.75, 1023.5,
          4194304.5, 4194305.5, -4194305.5, 8388607.0, 8388609.0, -16777216.0]


def main():
    values = HALVES + OTHERS
    cases = []
    for i in range(len(values)):
        u = [values[(i + k) % len(values)] for k in (0, 3, 6, 11)]
        even = [float(round(c)) for c in u]
        up = [math.floor(c + 0.5) if abs(c) < 1024.0 and abs(c) != 0.49999997 else None for c in u]
        cases.append(([u], {0: even, 1: even[:1] * 4, 2: up}))
    finish([check_all("vk_round_even.frag", cases, tolerance=0.0)])


if __name__ == "__main__":
    main()
