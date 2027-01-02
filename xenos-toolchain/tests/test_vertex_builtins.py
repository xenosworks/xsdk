#!/usr/bin/env python3
"""gl_PointSize and gl_ClipDistance hold in a vertex shader the unroller takes, one with an if, a loop or a local stored
twice (xsdk:src/xsc_unroll.c, slot_of). It dropped both, from a time when xost exported neither: the points kept the
size the render state gives them and nothing was clipped.

A size is merged by a select as a varying is. A clip distance is no instruction but a plane the GPU tests against the
position it's given (test_clip_distance.py), so it's kept where every path has its own position's distance to one plane,
and refused where it would take a select: a plane an arm, a constant, a position that moves after.

Each shader runs on xdis/simulate.py, the optimiser off and on, on both paths of its ifs.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_clip_distance import block_register  # noqa: E402
from test_local_stores import OPOS, module  # noqa: E402
from test_part_store import check_refused, check_vertex  # noqa: E402
from test_point_sprite import OPTS  # noqa: E402
from test_scalar_lanes import finish  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import LowerError, lower_ex  # noqa: E402

P = [7.0, 9.0, 11.0, 13.0]
Q = [-7.0, -9.0, 11.0, 13.0]
C = [0.5, 2.0, 3.0, 4.0]
SUM = [4.0 * c for c in C]
ANY = [None] * 3

# Each shader's point size and other exports, for a position and the colour C.
SIZES = [
    ("vk_point_size_before.vert", P, C[1], C),
    ("vk_point_size_before.vert", Q, C[1], Q),
    ("vk_point_size_arms.vert", P, C[1], C),
    ("vk_point_size_arms.vert", Q, C[2], Q),
    ("vk_point_size_after.vert", P, C[2], C),
    ("vk_point_size_after.vert", Q, 2.0 + C[3], C),
    ("vk_point_size_after.vert", [7.0, -9.0, 11.0, 13.0], C[2] + C[3], C),
    ("vk_point_size_loop.vert", P, SUM[1], SUM),
]
# Each shader's planes, (n, the push constant that holds it).
PLANES = {
    "vk_clip_branch.vert": [(0, 1), (1, 0), (2, 2)],
    "vk_clip_arms.vert": [(0, 2)],
    "vk_clip_loop.vert": [(0, 0), (1, 1), (2, 2)],
}
CLIPPED = [
    ("vk_clip_branch.vert", P, {OPOS: P, 0: C}),
    ("vk_clip_branch.vert", Q, {OPOS: Q, 0: Q}),
    ("vk_clip_arms.vert", P, {OPOS: P, 0: C, OPTS: [5.0] + ANY}),
    ("vk_clip_arms.vert", Q, {OPOS: C, 0: C, OPTS: [3.0] + ANY}),
    ("vk_clip_loop.vert", P, {OPOS: [7.0, -9.0, 11.0, 13.0], 0: C}),
]
REFUSED = "gl_ClipDistance other than dot(gl_Position, a plane)"


def check_planes(name, planes):
    push = block_register(name, "push")
    want = [("clip", n, push + register) for n, register in planes]
    ok = True
    for optimize in (False, True):
        try:
            got = sorted(e for e in lower_ex(module(name), XSDK_REGISTERS, optimize)[1] if e[0] == "clip")
        except LowerError as error:
            got = f"refused: {error}"
        print(f"  {'PASS' if got == want else 'FAIL'} {name}, optimiser {'on' if optimize else 'off'}: planes {got}")
        ok = ok and got == want
    return ok


def main():
    results = [check_vertex(name, [position, C], {OPOS: position, OPTS: [size] + ANY, 0: color})
               for name, position, size, color in SIZES]
    results += [check_planes(name, planes) for name, planes in PLANES.items()]
    results += [check_vertex(name, [position, C], wants) for name, position, wants in CLIPPED]
    finish(results + [check_refused(f"vk_clip_{name}.vert", REFUSED) for name in ("two_planes", "moved", "constant")])


if __name__ == "__main__":
    main()
