#!/usr/bin/env python3
"""Arrays, matrices, blocks and structs between stages, and arrays and matrices of attributes, take a location for each
vector they hold (Vulkan 1.0, "Location Assignment"; xsdk:src/xsc_resolve.c, xsdk_xsc_split_varyings). xost gave each
one register: k[1] of in vec4 k[2] was k[0].y in every lane, an output array stored whole exported the wrong lanes, a
matrix its first column and a block nothing.

Each shader runs on xdis/simulate.py, the optimiser off and on. vk_stage_outputs.vert's exports are fed to
vk_stage_inputs.frag, which declares the same, so the two stages are seen to agree on the locations. Refused, where
they gave a wrong value: an index known only when the shader runs, locations past the interpolators, a component
decoration and an HLSL array at one semantic. vk_stage_copy.frag copies an array whole into a local.
vk_matrix_product.frag is a colour that is a matrix's product alone, which exported nothing (src/xsc_lower.c,
xsdk_xsc_emit_value).
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
from test_local_stores import OPOS, module  # noqa: E402
from test_part_store import check_refused, check_vertex  # noqa: E402
from test_scalar_lanes import check_all, differ, finish  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import LowerError, lower_ex  # noqa: E402

# A row a location, no two lanes the same.
ROWS = [[i + 1.0, 0.5 - i, 0.25 * i * i, 2.0 - 0.5 * i] for i in range(12)]
P = [7.0, 9.0, 11.0, 13.0]
C = [0.5, 2.0, 3.0, 4.0]
ONES = [1.0, 2.0, 0.0, -1.0]


def times(columns, vector):
    return [sum(c[lane] * x for c, x in zip(columns, vector)) for lane in range(len(columns[0]))]


def dots(vector, columns):
    return [sum(a * b for a, b in zip(vector, column)) for column in columns]


def pixels():
    r = ROWS
    signs = [r, [[-x for x in r[0]]] + r[1:]]
    return {
        "vk_stage_array.frag": [([*r], {
            0: r[1], 1: [a + 2.0 * b for a, b in zip(r[0], r[1])], 2: [r[4][1], r[4][0], r[2][0], r[1][2]],
            3: [r[8][0], r[5][0], r[10][1], r[9][0]]})],
        "vk_stage_array_loop.frag": [([*s], {
            0: times(s[:3], (1.0, 2.0, 3.0)), 1: [s[0][0], s[1][1], s[2][2], 1.0],
            2: times([s[3][:2] + s[6][:2], s[5][:2] + s[4][:2]], (1.0, 2.0)),
            3: s[2] if s[0][0] > 0.0 else s[1]}) for s in signs],
        "vk_stage_matrix.frag": [([*r], {
            0: times(r[:4], ONES), 1: dots(ONES, r[:4]), 2: r[2],
            3: times([c[:3] for c in r[4:7]], (1.0, 2.0, 3.0)) + [r[3][1]]})],
        "vk_stage_block.frag": [([*r], {
            0: r[0], 1: r[2][:2] + [r[7][2], r[7][0]], 2: times([r[5][:2], r[6][:2]], (1.0, 2.0)) + r[6][:2],
            3: [x * r[10][1] for x in r[8]]})],
        "vk_stage_copy.frag": [([*r], {0: r[1]})],
    }


def outputs(p):
    color = [C[0], 6.0 if p[0] > 0.0 else C[1], C[2], 1.0]
    return {OPOS: p, 0: C, 1: p, 2: p[:2], 3: [1.0, C[0]], 4: color, 5: [5.0, -6.0, 7.0], 7: [2.0 * x for x in C[:2]],
            8: [3.0 * x for x in C[:2]], 9: p, 10: C[2:], 11: [2.0, 3.0]}


def check_pair(p):
    """The pixel shader on the vertex shader's exports by location, a lane it doesn't write a 9."""
    out = outputs(p)
    want = {0: [a + 100.0 * b for a, b in zip(C, p)], 1: out[2] + out[3], 2: [out[4][1], out[5][1]] + out[8],
            3: [a + b for a, b in zip(out[10] + out[11], p)]}
    ok = True
    for optimize in (False, True):
        try:
            blob, manifest = lower_ex(module("vk_stage_outputs.vert"), XSDK_REGISTERS, optimize)
            pixel, literals = lower_ex(module("vk_stage_inputs.frag"), XSDK_REGISTERS, optimize)
            exports = simulate.run(blob, {0: [0.0] * 4}, {r: list(v) for r, v in manifest},
                                   vertex_fetch=lambda n, fetch, index: [C, p][n]).exports
            inputs = {i: list(exports.get(i, [9.0] * 4)) for i in range(16)}
            colors = simulate.run(pixel, inputs, {r: list(v) for r, v in literals}).exports
            failures = [f"colour {i} {colors[i]}, not {w}" for i, w in want.items() if differ(colors[i], w)]
        except LowerError as error:
            failures = [f"refused: {error}"]
        print(f"  {'FAIL' if failures else 'PASS'} the pair at {p}, optimiser {'on' if optimize else 'off'}: "
              + (failures[0] if failures else f"{len(want)} colours"))
        ok = ok and not failures
    return ok


REFUSED = {
    "vk_stage_index.frag": "a run-time index into an array, matrix or block between stages",
    "vk_stage_locations.frag": "past the stage's 16",
    "vk_stage_component.frag": "at a component of its location but the first",
    "hlsl/refused_array_ps.hlsl": "an array or matrix with an HLSL semantic",
}


def main():
    results = [check_all(name, cases) for name, cases in pixels().items()]
    results.append(check_vertex("vk_stage_whole.vert", [P, C], {
        OPOS: P, 0: C, 1: P, 2: C, 3: P, 4: C[::-1], 5: [1.0] * 4, 6: P}))
    moved = [-7.0, 9.0, 11.0, 13.0]
    results += [check_vertex("vk_stage_outputs.vert", [p, C], outputs(p)) for p in (P, moved)]
    results += [check_pair(p) for p in (P, moved)]
    results.append(check_vertex("vk_stage_attributes.vert", [P, C] + ROWS[2:8], {
        OPOS: P, 0: [a + b + 10.0 * c for a, b, c in zip(C, ROWS[2], ROWS[3])],
        1: times(ROWS[4:8], (1.0, 2.0, 3.0, 4.0)), 2: ROWS[7]}))
    results.append(check_all("vk_matrix_product.frag", [([C], {0: times(ROWS[:4], C)})], ROWS[:4]))
    finish(results + [check_refused(name, reason) for name, reason in REFUSED.items()])


if __name__ == "__main__":
    main()
