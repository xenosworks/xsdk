#!/usr/bin/env python3
"""A shader's own arrays, structs and matrices, each vector of them a variable of its own (xsdk:src/xsc_resolve.c,
xsdk_xsc_split_locals). xost gave a local one register, so vec4 t[2] = vec4[2](a, b); o = t[1]; was b.x or a.x in every
lane and so was a struct's second member, a store at an index only the pixel knew was dropped, and stores into part of
one, an if/else that assigns one and a block's copied whole were refused.

Each shader runs on xdis/simulate.py, the optimiser off and on, against the same worked out here: arrays of floats,
vectors, ints and bools, structs nested with arrays and through functions, and matrices, stored whole and in part, in
arms and in loops, copied from push constants, an input's array and to an output's; in both stages, GLSL's and HLSL's.
Refused: an index only the pixel knows, but a constant array's, and a local of more than 512 vectors.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
from test_local_stores import OPOS, module  # noqa: E402
from test_part_store import check_refused, check_vertex  # noqa: E402
from test_scalar_lanes import differ, finish  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import LowerError, lower_ex  # noqa: E402
from xsc.resolve import resolve_interface  # noqa: E402

A = [2.0, 3.0, -1.0, 0.5]
B = [1.5, -2.0, 4.0, 7.0]
# A pixel in each arm of the ifs on a.x and b.x.
PAIRS = [(a, b) for a in (A, [-2.0] + A[1:]) for b in (B, [-1.5] + B[1:])]
M = [[1.0, 2.0, 3.0, 4.0], [5.0, 6.0, 7.0, 8.0], [-1.0, -2.0, 0.5, 0.25], [2.0, 0.0, 1.0, 3.0]]
ROWS = [[10.0 * i + j for j in range(4)] for i in range(4)]
FLOATS = [0.125, 0.25, 0.5]
INDEX = "a run-time index into a local array other than a constant one's whole element"


def add(*terms):
    """The sum of (vector, scale) pairs."""
    return [sum(v[lane] * scale for v, scale in terms) for lane in range(len(terms[0][0]))]


def times(columns, vector):
    return add(*zip(columns, vector))


def dots(vector, columns):
    return [sum(x * y for x, y in zip(vector, c)) for c in columns]


def elements(a, b):
    return {0: b, 1: b, 2: b[2:] + [b[0], a[1]], 3: b if a[0] > 0 else a}


def arrays(a, b):
    first = add((b, 2.0)) if a[0] > 0 else a
    third = [b[3], a[1] + b[1], b[1], a[3] + b[3]]
    pair, f = (b[:2], [1.0, a[3], 3.0]) if b[0] > 0 else (a[2:], [4.0, 5.0, b[3]])
    return {0: b, 1: add((first, 1.0), ([b[0], 9.0, b[2], b[3]], 10.0), (third, 100.0)), 2: pair + f[1:],
            3: [int(a[1]) + 7, 1.0 if b[0] > 0 else 2.0, b[2], a[1]]}


def structs(a, b):
    part = (b[:2] + [5.0, b[3]], a)
    x, y = (a, b) if a[0] > 0 else part
    x, y = (b[:3] + [a[3]], y) if b[0] > 0 else (y, x)
    return {0: add((b, 1.0), (a, 10.0), (b, 100.0)),
            1: add((part[0], 1.0), (part[1], 10.0), ([c * c for c in a], 100.0)), 2: add((x, 1.0), (y, 10.0)),
            3: add((part[1], 3.0))}


def matrices(a, b):
    moved = [M[0], a, [9.0] + M[2][1:], M[3]]
    n = [a[:3], b[:3], [1.0] * 3] if a[0] > 0 else [[2.0 * (i == j) for i in range(3)] for j in range(3)]
    return {0: [x + M[2][3] for x in M[1]], 1: times(moved, b), 2: [3.0, 4.0, 2.0 * M[1][2], times(M, M[3])[0]],
            3: times(n, b[:3]) + [n[1][1]]}


def loops(a, b, count):
    x, y = list(a), list(b)
    for _ in range(count):
        y = add((y, 1.0), (x, 1.0))
        x[0] = y[3]
    return {0: add((a, 3.0), (b, 1.0), (a, 10.0), (b, 10.0)), 1: add((b, 1.0), (a, 2.0)),
            2: add((a[:3] + [5.0], 1.0), (b[:3] + [6.0], 1.0)), 3: y}


def blocks(first, second):
    moved = FLOATS[::-1] + [1.0]
    return {0: add((ROWS[3], 1.0), (ROWS[1], 10.0)), 1: add((moved, 1.0), (ROWS[3], 1.0)),
            2: ROWS[0] if first[0] > 0 else second, 3: add((ROWS[1], 1.0), (ROWS[3], 1.0))}


def vertex(p, q):
    rows = [add((p, float(i)), (q, 1.0)) for i in range(3)]
    if p[0] > 0:
        rows[1][2] = 6.0
    return {OPOS: add((times(M[:3] + [q], p), 1.0), (q, 1.0)), 0: rows[0], 1: rows[1], 2: rows[2]}


def hlsl(a, b):
    """mul(v, m) is a sum of the matrix's rows and mul(m, v) a dot with each; m[i] is a row."""
    x, y = ROWS[:2][::-1] if a[0] > 0 else ROWS[:2]
    n = [M[0], b, M[2][:3] + [7.0], M[3]]
    return {0: add((x, 1.0), (y, 10.0)), 1: add((ROWS[0], 1.0), (a, 2.0), ([ROWS[2][0], b[0], b[3], ROWS[2][3]], 3.0)),
            2: times(n, a), 3: add((dots(a, n), 1.0), (b, 1.0))}


def products(a, b):
    n = [M[0], b, M[2], M[3]]

    def product(x, y):
        return [times(y, row) for row in x]

    return {0: times(product(n, ROWS), a), 1: dots(a, product(ROWS, n)), 2: product(n, ROWS)[2],
            3: times(product(M, ROWS), a)}


def check(name, cases, constants=(), loops=None):
    """Every case, (registers, each export's lanes), the uniforms' registers from the first at constants."""
    ok = True
    for optimize in (False, True):
        try:
            blob, manifest = lower_ex(module(name), XSDK_REGISTERS, optimize)
        except LowerError as error:
            print(f"  FAIL {name}, optimiser {'on' if optimize else 'off'}: refused: {error}")
            return False
        block = next(iter(resolve_interface(module(name)).blocks), None)
        held = {block.reg + i: v for i, v in enumerate(constants)} if block else {}
        held.update({entry[0]: list(entry[1]) for entry in manifest if len(entry) == 2})
        failures = []
        for registers, wants in cases:
            exports = simulate.run(blob, dict(enumerate(registers)), held, loops=loops).exports
            failures += [f"{registers}: export {i} {exports.get(i)}, not {want}" for i, want in wants.items()
                         if i not in exports or differ(exports[i], want)]
        print(f"  {'FAIL' if failures else 'PASS'} {name}, optimiser {'on' if optimize else 'off'}: "
              + (failures[0] if failures else f"{len(cases)} cases"))
        ok = ok and not failures
    return ok


def main():
    push = M + ROWS + [FLOATS + [77.0]]
    turned = [list(row) for row in zip(*M)]
    results = [
        check("vk_local_element.frag", [(pair, elements(*pair)) for pair in PAIRS]),
        check("vk_local_array.frag", [(pair, arrays(*pair)) for pair in PAIRS]),
        check("vk_local_struct.frag", [(pair, structs(*pair)) for pair in PAIRS]),
        check("vk_local_matrix.frag", [(pair, matrices(*pair)) for pair in PAIRS], M),
        check("vk_local_loop.frag", [([A, B, [count, 9.0, -7.0, 5.0]], loops(A, B, count)) for count in (0, 1, 3)],
              loops={i: 255 for i in range(32)}),
        check("vk_local_block.frag", [([first, B], blocks(first, B)) for first in (A, [-2.0] + A[1:])], push),
        check("hlsl/local_aggregate_ps.hlsl", [(pair, hlsl(*pair)) for pair in PAIRS], ROWS[:2] + ROWS[:3] + turned),
        check("hlsl/local_matrix_ps.hlsl", [(pair, products(*pair)) for pair in PAIRS],
              turned + [list(column) for column in zip(*ROWS)]),
        check_vertex("hlsl/local_aggregate_vs.hlsl", [A, B], {
            OPOS: [A[0], 4.0] + A[2:], 0: B, 1: add((B, 1.0), (A, 10.0))}),
    ]
    results += [check_vertex("vk_local_aggregate.vert", [p, B], vertex(p, B), M) for p in (A, [-2.0] + A[1:])]
    results += [check_refused(f"vk_refused_{name}.frag", reason) for name, reason in (
        ("local_index", INDEX), ("local_store", INDEX), ("matrix_index", "or a local matrix"),
        ("local_long", "a local of more than 512 vectors"))]
    finish(results)


if __name__ == "__main__":
    main()
