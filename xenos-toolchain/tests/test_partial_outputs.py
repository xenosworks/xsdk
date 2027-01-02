#!/usr/bin/env python3
"""An output or a local stored in parts alone, o.rgb = c; o.a = 1.0;, compiles (xsdk:src/xsc_unroll.c, set_component).
It was refused, "part of % stored before the whole of it": the unroller inserts a component into the vector held, and
none was. A component never stored is undefined in GLSL, so xost gives it what costs nothing, and no check here reads
one: None in what's wanted.

Each shader runs on xdis/simulate.py, the optimiser off and on, on both paths of its ifs. vk_partial_read.frag, which
reads a colour it hasn't stored, stays refused.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_local_stores import OPOS  # noqa: E402
from test_part_store import check_refused, check_vertex  # noqa: E402
from test_scalar_lanes import check_all, finish  # noqa: E402

U = [2.0, 0.25, 3.0, 4.0]
LOW = [0.5, 0.25, 3.0, 4.0]
V = [7.0, 9.0, 11.0, 13.0]
P = [7.0, 9.0, 11.0, 13.0]
Q = [-7.0, 9.0, 11.0, 13.0]


def branched(u):
    if u[0] > 1.0:
        return {0: V[:3] + [0.25], 1: u[2:] + V[2:], 2: [u[0], 7.0, u[2], 0.5]}
    return {0: u, 1: [V[1], V[0]] + V[2:], 2: u[:3] + [0.5]}


def locals_(u):
    return {0: [2.0 * x + 1.0 for x in u[:3]] + [V[0] + 1.0], 1: [i * x for i, x in enumerate(u)],
            2: [V[0], 5.0 if u[0] > 1.0 else V[2], V[1], 1.0]}


def main():
    finish([
        check_all("vk_partial.frag", [([U, V], {
            0: U[:3] + [1.0], 1: [None, V[0], None, None], 2: [V[1], 2.0 * U[1], 2.0 * U[0], V[0]],
            3: [0.0, V[1] + 1.0, U[1], None]})]),
        check_all("vk_partial_branch.frag", [([u, V], branched(u)) for u in (U, LOW)]),
        check_all("vk_partial_local.frag", [([u, V], locals_(u)) for u in (U, LOW)]),
        *(check_vertex("vk_partial.vert", [p, U], {
            OPOS: [2.0 * x for x in p[:3]] + [1.0], 0: U[:3] + [p[0]],
            1: [9.0 if p[0] > 0.0 else U[2], U[3], None, None]}) for p in (P, Q)),
        check_refused("vk_partial_read.frag", "read before write"),
    ])


if __name__ == "__main__":
    main()
