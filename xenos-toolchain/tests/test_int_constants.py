#!/usr/bin/env python3
"""An int in a composite constant is its number, as a register holds ints as floats (xsdk:src/xsc_lower.c,
xsdk_xsc_scalar_const). Its 32 bits were read as a float's, so greaterThan(k, ivec3(3)) compared k with 4e-45, a colour
uvec4(1u) came out 1.4e-45 in each channel and ivec4(-1, ...) NaN, and a flat varying set to constants held as much.

Each shader runs on xdis/simulate.py, the optimiser off and on.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_local_stores import OPOS  # noqa: E402
from test_part_store import check_vertex  # noqa: E402
from test_scalar_lanes import check_all, finish  # noqa: E402

POSITION = [7.0, 9.0, 11.0, 13.0]


def compared(k, n):
    last = [2, 2]
    return {
        0: [float(x > 3) for x in k] + [1.0],
        1: [float(k == [5, -2, 9])] + [float(a != b) for a, b in zip(k, [5, 3, 9])],
        2: [2.0 if n[0] > 3 else 1.0, 2.0 if n[1] > 70000 else 1.0, float(n[0] == 3), float(n[1] == 70001)],
        3: [float(k[0] <= last[0]), float(k[1] <= last[1]), float(k[0] > 1), float(k[1] > -1)],
    }


def main():
    ints = [[5, -2, 9], [5, 3, 9], [4, 1, 3], [2, 4, 0]]
    index = [3, 0, 4, 1]
    finish([
        check_all("vk_int_constant_compare.frag",
                  [([k + [9.0], n + [9.0, 9.0]], compared(k, n)) for k in ints for n in ([3, 70001], [4, 70000])]),
        check_all("vk_int_constant_colors.frag", [([], {
            0: [1.0] * 4, 1: [-1.0, 2.0, -3.0, 0.0], 2: [5.0, 70000.0, 3e9, 0.0], 3: [-2.0 ** 31, 65536.0]})]),
        check_all("hlsl/int_constant_ps.hlsl", [([k + [9.0]], {0: [
            on if x > than else off for x, than, on, off in zip(k, (4, -5, 4), (1, 2, 3), (0, 0.25, 0.5))] + [1.0]})
            for k in ints]),
        check_vertex("vk_int_constant.vert", [POSITION, index], {
            OPOS: POSITION, 0: [3.0, -4.0], 1: [1.0, 70000.0, 0.0], 2: index[:3], 3: [1.0, 0.0, 1.0, 1.0]}),
    ])


if __name__ == "__main__":
    main()
