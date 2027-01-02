#!/usr/bin/env python3
"""Every store to a colour output, and to a local an if/else assigns, counts (xsdk:src/xsc_lower_fragment.c,
check_stored_last, stored_whole and plan_selection). The fragment lowering plans the shader's first if/else, and took
the last store it met in the module for the value of a colour that one didn't set: a second if/else always gave its
else arm, and a store after an if/else that sets the colour, or into part of it, was dropped. It now refuses those, and
the unroller, which runs both arms and merges what they leave apart, takes them (xsdk:src/xsc_compile.c, lower_pixel).

Each vk_branch_*.frag is one such shape, on xdis/simulate.py, the optimiser off and on, for a pixel each way through.
vk_branch_early_return.frag, vk_branch_outputs.frag and vk_branch_discard.frag came out right before too.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import differ, finish, run  # noqa: E402

DEPTH_EXPORT = 61
KILLED = "killed"
# u.x picks the first if/else's arm, u.y the second's, or u.z and u.y are what the first gives it.
INPUTS = [[x, y, z, 1.0] for x in (0.75, -0.75) for y in (0.25, 2.0) for z in (0.125, 3.0)]


def splat(value):
    return [float(value)] * 4


def merged(u):
    return u[2] if u[0] > 0 else u[1]


# What each shader's GLSL gives, by export.
WANTS = {
    "second": lambda u: [1.0 if merged(u) < 0.5 else 2.0, merged(u), 0.0, 1.0],
    "second_if": lambda u: u if merged(u) < 0.5 else splat(2),
    "twice": lambda u: splat(3 if u[1] > 0.5 else 1 if u[0] > 0 else 2),
    "then_store": lambda u: u,
    "no_else_store": lambda u: u,
    "arm_store": lambda u: u if u[0] > 0 else splat(3),
    "local_again": lambda u: [merged(u) * 2.0] + u[1:],
    "arm_colour": lambda u: splat(8 if u[0] > 0 else 9),
    "arm_return": lambda u: splat(u[2] if u[0] > 0 else 9),
    "return": lambda u: splat(1 if merged(u) < 0.5 else merged(u)),
    "part": lambda u: [5.0] + (u[1:] if u[0] > 0 else [2.0] * 3),
    "arm_part": lambda u: u[:3] + [5.0] if u[0] > 0 else splat(2),
    "discard_part": lambda u: KILLED if u[1] > 0.5 else [5.0] + u[1:],
    "bool": lambda u: splat(1 if u[2] > 2.0 or u[0] <= 0 else 2),
    "depth": lambda u: {0: splat(1 if merged(u) < 0.5 else 2), DEPTH_EXPORT: [merged(u) * 0.125]},
    "discard": lambda u: KILLED if u[1] > 0.5 else splat(1 if merged(u) < 0.5 else 2),
    "outputs": lambda u: {0: splat(merged(u)), 1: splat(1 if merged(u) < 0.5 else 2)},
    "early_return": lambda u: splat(1) if u[0] > 0 else u,
}


def wrong(name, u, want, optimize):
    result = run(name, [u], optimize)
    if result.killed or want == KILLED:
        return None if result.killed == (want == KILLED) else f"killed {result.killed}"
    wants = want if isinstance(want, dict) else {0: want}
    return next((f"export {i} {result.exports[i]}, not {lanes}" for i, lanes in wants.items()
                 if differ(result.exports[i], lanes)), None)


def check(name, want):
    ok = True
    for optimize in (False, True):
        found = [f"{u}: {failure}" for u in INPUTS if (failure := wrong(name, u, want(u), optimize))]
        print(f"  {'FAIL' if found else 'PASS'} {name}, optimiser {'on' if optimize else 'off'}: "
              + (found[0] if found else f"{len(INPUTS)} pixels"))
        ok = ok and not found
    return ok


def main():
    finish([check(f"vk_branch_{name}.frag", want) for name, want in WANTS.items()])


if __name__ == "__main__":
    main()
