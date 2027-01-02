#!/usr/bin/env python3
"""A scalar int or uint input fills all four lanes when it's read (xsdk:src/xsc_lower.c, int_load). An interpolant or
attribute of one component holds it in x alone, and y, z and w hold what the vertex shader or the fetch left. A float's
was spread over a register; an int's was read as it stood, so vec4(k > 3 ? 1.0 : 0.0), float(k) * 0.5, k / 3 and the
rest came out a lane apart, an if/else on it took an arm a channel, and a loop breaking at it gave each channel its own
count.

Each shader runs on xdis/simulate.py, the optimiser off and on, for k from 0 to 4, the pixel's other lanes holding 9, -7
and 5 and the attribute fetched as (k, 0, 0, 1). bool_input_ps.hlsl is HLSL's bool interpolant, held the same way.
"""
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_local_stores import OPOS  # noqa: E402
from test_part_store import check_vertex  # noqa: E402
from test_scalar_lanes import check_all, finish  # noqa: E402

U = [0.5, 2.0, 3.0, 4.0]
POSITION = [7.0, 9.0, 11.0, 13.0]
REST = [9.0, -7.0, 5.0]
VALUES = [1.0, 2.0, 4.0, 8.0, 16.0]
ROWS = [[10.0 * i + j for j in range(4)] for i in range(5)]


def splat(value):
    return [float(value)] * 4


def compared(k, q):
    return {0: splat(k > 3), 1: U if k > 3 else splat(9), 2: splat(q == 3), 3: splat(2 if k > 3 and q < 9 else 5)}


def arithmetic(k):
    return {0: splat(k * 0.5), 1: splat(k // 3 + k % 3 * 0.25), 2: splat((k << 1) + (k & 1) * 0.5),
            3: [x * k * 0.25 for x in U]}


def flow(k):
    return {0: splat(U[0] if k > 3 else 0.5), 1: [x * min(k, 4) for x in U], 2: splat(VALUES[k]),
            3: splat(math.sqrt(k))}


def main():
    counts = range(5)
    results = [
        check_all("vk_int_input_compare.frag",
                  [([[k] + REST, [q] + REST, U], compared(k, q)) for k in counts for q in (3, 12)]),
        check_all("vk_int_input_arithmetic.frag", [([[k] + REST, U], arithmetic(k)) for k in counts]),
        check_all("vk_int_input_flow.frag", [([[k] + REST, U], flow(k)) for k in counts]),
        check_all("hlsl/bool_input_ps.hlsl", [([[lit] + REST], {0: splat(1.0 if lit else 0.25)}) for lit in (0, 1)]),
    ]
    for k in counts:
        attribute = [k, 0.0, 0.0, 1.0]
        results.append(check_vertex("vk_int_input.vert", [POSITION, attribute], {
            OPOS: POSITION, 0: splat(1.0 if k > 3 else 0.25), 1: [x + k * 0.5 for x in ROWS[k]]}, ROWS))
        results.append(check_vertex("vk_uint_input.vert", [POSITION, attribute], {
            OPOS: POSITION, 0: POSITION if k == 4 else splat(9)}))
    finish(results)


if __name__ == "__main__":
    main()
