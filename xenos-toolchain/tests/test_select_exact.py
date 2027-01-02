#!/usr/bin/env python3
"""A select gives the arm it picks, whatever the other holds (xsdk:src/xsc_lower.c, select_value). It was
f + (t - f) * c, which rounds the smaller arm away, x > 0 ? 1.0 : 1e9 giving 0, and gives NaN where the arm not picked
is infinite or NaN, as mix(1.0 / u, vec4(0), equal(u, vec4(0))) has it.

vk_select_exact.frag selects with ?: and with mix by a bvec on xdis/simulate.py, the optimiser off and on.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import check_all, finish  # noqa: E402

INPUTS = ([2.0, 0.5, -4.0, 8.0], [-2.0, 0.5, 4.0, -8.0], [0.0, 3.0, 0.0, 0.5], [2.0, -0.0, 1.0, 0.0])


def main():
    cases = []
    for u in INPUTS:
        x, y, z, w = u
        big = [1e9, 0.1, x, y]
        cases.append(([u], {
            0: [1.0 if x > 0 else 1e9, 1e9 if x > 0 else 1.0, y if x > 0 else 1e30, 1.0 if x > 0 else 0.0],
            1: [0.0 if c == 0 else 1.0 / c for c in u],
            2: [y / x if x else 0.25, y / x if x else 0.5, 1e9 if x > 0 else z, 3.0 if y > 0 else w],
            3: [b if c < 0 else a for a, b, c in zip([0.1, 1e9, z, w], big, u)],
        }))
    finish([check_all("vk_select_exact.frag", cases)])


if __name__ == "__main__":
    main()
