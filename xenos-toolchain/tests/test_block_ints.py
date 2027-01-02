#!/usr/bin/env python3
"""An int, a uint or a bool in GLSL's uniforms is refused where its value is read (xsdk:src/xsc_lower.c,
refuse_uniform_int). A block holds an int's 32 bits, which the shader core reads as a float's, 3 as 4.2e-45, and it has
no instruction that turns them into a number. A scalar was refused; a vector compiled, so greaterThan(k, pc.v) compared
k with next to nothing.

Each of GLSL's is refused with what to use in its place, in a push constant, a uniform block and a bare uniform, in both
stages. One no one reads isn't, nor is a loop's count, which goes to a loop constant (src/xsc_lower_flow.c). HLSL's are
set as floats, as D3D9 sets them (docs/scope/50-hlsl.md): block_ints_ps.hlsl reads them on xdis/simulate.py. A vector of
them read whole was left out of the constant table, and one sharing its register read where the host doesn't set it.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
from test_local_aggregates import check  # noqa: E402
from test_local_stores import module  # noqa: E402
from test_part_store import check_refused  # noqa: E402
from test_scalar_lanes import differ, finish  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import lower_ex  # noqa: E402
from xsc.native import constant_table  # noqa: E402
from xsc.resolve import resolve_interface  # noqa: E402

REASON = "use a float or a vec"
REFUSED = ("vk_block_ivec.frag", "vk_block_ivec_part.frag", "vk_block_uvec.frag", "vk_block_bvec.frag",
           "vk_block_ivec_array.frag", "vk_block_ivec_struct.frag", "vk_block_int_scalar.frag",
           "vk_block_ivec_ubo.vert", "uniform_ivec.frag")
A = [2.0, 3.0, -1.0, 0.5]
X = [1.0, 2.0, 4.0, 8.0]
# HLSL's uniforms by name, each member's registers; 77 is in no member. one shares a register with limits, so xost gives
# it one of its own.
GLOBALS = {"n": [[4.0, 9.0, -7.0, 77.0]], "lit": [[1.0, 0.0, 0.0, 1.0]], "rows": [[77.0] * 4, [5.0, -6.0, 7.0, 0.0]],
           "t": [X, [6.0, 2.0, 8.0, 77.0]], "limits": [[6.0, 3.0, 8.0, 77.0]], "one": [[1.0, 77.0, 77.0, 77.0]]}


def check_hlsl():
    name = "hlsl/block_ints_ps.hlsl"
    want = {0: [1.0, 0.0, 1.0, 1.0], 1: [6.0, -6.0, 7.0, 1.0], 2: [1.0, 0.0, 1.0, 0.0]}
    slots = {slot.name: slot.reg for slot in resolve_interface(module(name)).constants}
    ok = True
    for optimize in (False, True):
        blob, manifest = lower_ex(module(name), XSDK_REGISTERS, optimize)
        held = {slots[member] + i: row for member, rows in GLOBALS.items() for i, row in enumerate(rows)}
        held.update({entry[0]: list(entry[1]) for entry in manifest if len(entry) == 2})
        exports = simulate.run(blob, {0: A}, held).exports
        failures = [f"export {i} {exports.get(i)}, not {w}" for i, w in want.items() if differ(exports[i], w)]
        table = {entry[0]: entry[2] for entry in constant_table(blob)}
        failures += [f"{member} at {table.get(member)} in the constant table, not {slots[member]}" for member in GLOBALS
                     if table.get(member) != slots[member]]
        print(f"  {'FAIL' if failures else 'PASS'} {name}, optimiser {'on' if optimize else 'off'}: "
              + (failures[0] if failures else f"{len(want)} exports"))
        ok = ok and not failures
    return ok


def main():
    counted = [x + 3.0 * a * (1.0 + 0.5 + 0.25) for x, a in zip(X, A)]
    bits = [[4.2e-45] * 4] * 5
    finish([check_refused(name, REASON) for name in REFUSED] + [
        check("vk_block_int_unread.frag", [([A], {0: counted})], [X] + bits, {i: 3 for i in range(32)}),
        check_hlsl()])


if __name__ == "__main__":
    main()
