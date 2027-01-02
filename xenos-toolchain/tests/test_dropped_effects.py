#!/usr/bin/env python3
"""What a shader does past its outputs' values isn't dropped (xsdk:src/xsc_spirv.c, xsdk_xsc_spirv_discards, and
src/xsc_resolve.c, xsdk_xsc_check_effects). For Vulkan 1.3 glslang makes discard an OpDemoteToHelperInvocation, and
terminateInvocation is an OpTerminateInvocation; xost knew OpKill alone, so neither killed a pixel. A store to a storage
buffer or an image and an atomic operation vanished too, and are refused.

vk_demote.frag, vk_terminate.frag and vk_demote_kill.frag are one shader with each of the three: xdis/simulate.py kills
the pixels its GLSL discards, and the three give the same bytes.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_local_stores import module  # noqa: E402
from test_part_store import check_refused  # noqa: E402
from test_scalar_lanes import differ, finish, run  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import lower_ex  # noqa: E402

KILL = "vk_demote_kill.frag"
SHADERS = (KILL, "vk_demote.frag", "vk_terminate.frag")
A = [2.0, 3.0, -1.0, 0.5]
B = [0.5, 1.5, 4.0, 7.0]
# A pixel kept, then one for each discard: the function's, the loop's first and second pass's, and the arm's.
PIXELS = ((A, B), ([-2.0] + A[1:], B), (A, [-0.5] + B[1:]), (A, [0.5, 0.5] + B[2:]), (A, B[:2] + [6.0, 7.0]))
REFUSED = {
    "vk_demote_branch.frag": "a discard in block",
    "vk_buffer_store.frag": "a store to other than an output or a local",
    "vk_buffer_atomic.frag": "an atomic operation",
    "vk_image_store.frag": "a store to an image",
}


def check_kills(name, optimize):
    failures = []
    for i, (a, b) in enumerate(PIXELS):
        result = run(name, [a, b], optimize)
        want = [2.0 * x + 2.0 * y for x, y in zip(a, b)][:3] + [1.0]
        if result.killed != (i > 0):
            failures.append(f"{a}, {b}: {'killed' if result.killed else 'kept'}")
        elif not i and differ(result.exports[0], want):
            failures.append(f"{a}, {b}: {result.exports[0]}, not {want}")
    same = lower_ex(module(name), XSDK_REGISTERS, optimize) == lower_ex(module(KILL), XSDK_REGISTERS, optimize)
    if not same:
        failures.append("not the bytes of the OpKill shader")
    print(f"  {'FAIL' if failures else 'PASS'} {name}, optimiser {'on' if optimize else 'off'}: "
          + (failures[0] if failures else f"{len(PIXELS)} pixels"))
    return not failures


def main():
    results = [check_kills(name, optimize) for name in SHADERS for optimize in (False, True)]
    finish(results + [check_refused(name, reason) for name, reason in REFUSED.items()])


if __name__ == "__main__":
    main()
