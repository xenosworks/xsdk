#!/usr/bin/env python3
"""A store into part of an output counts, with no loop, if or discard in the shader (xsdk:src/xsc_unroll.c,
stores_again). The lowering takes an output's value from its last whole store, so o = u; o.x = 5.0; gave u, and
o.a = 1.0, a swizzle's stores and a varying's went as silently. gl_Position's was worse: gl_Position.x = 5.0 gave 5 in
every lane. The unroller, which holds each output's value and inserts into it, now takes such a shader.

Each shader runs on xdis/simulate.py, the optimiser off and on. vk_part_store_before.frag, a part before the whole, was
right before too. Refused, where they gave a wrong value: stores the loop of a bare uniform int has no place for
(src/xsc_lower_loop.c, check_stores).
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
from test_local_stores import OPOS, module, push_constants  # noqa: E402
from test_point_sprite import OPTS  # noqa: E402
from test_scalar_lanes import check_all, differ, finish  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import LowerError, lower_ex  # noqa: E402

U = [0.5, 2.0, 3.0, 4.0]
V = [7.0, 9.0, 11.0, 13.0]

PIXEL = {
    "vk_part_store.frag": {0: [5.0, 2.0, 3.0, 4.0], 1: [0.5, 9.0, 7.0, 4.0], 2: [7.0, 9.0, 11.0, 4.0],
                           3: [0.5, 2.0, 3.0, 1.0]},
    "vk_part_store_twice.frag": {0: [5.0, 2.0, 3.0, 9.0], 1: [6.0, 2.0, 3.0, 4.0], 2: V},
    "vk_part_store_read.frag": {0: [2.0, 2.0, 3.0, 4.0], 1: [3.5, 14.0, 21.0, 4.0], 2: [21.0, 14.0, 3.5, 13.0]},
    "vk_part_store_whole.frag": {0: [1.0, 4.0, 6.0, 1.0]},
    "vk_part_store_second.frag": {0: U, 1: [5.0, 9.0, 11.0, 13.0]},
    "vk_part_store_before.frag": {0: U},
}
# With V the position and U the colour.
VERTEX = {
    "vk_part_store.vert": {OPOS: [5.0, 9.0, 11.0, 13.0], 0: [0.5, 7.0, 9.0, 4.0], 1: [2.0, 2.0, 3.0, 4.0]},
    "vk_part_store_flip.vert": {OPOS: [7.0, -9.0, 12.0, 13.0], 0: U},
}
# With V the position alone.
POSITION = {
    "vk_part_store_position.vert": {OPOS: [7.0, 9.0, 11.0, 1.0], 0: V},
    "vk_part_store_point_size.vert": {OPOS: V, 0: [5.0, 9.0, 11.0, 13.0], OPTS: [3.0, None, None, None]},
}
REFUSED = {
    "loop_uniform_part.frag": "a store but the accumulator's, the counter's and the output's",
    "loop_uniform_twice.frag": "a store but the accumulator's, the counter's and the output's",
}


def check_vertex(name, attributes, wants, push=()):
    """The vertex shader's exports, attributes its inputs' lanes by location, which it fetches from the last."""
    ok = True
    for optimize in (False, True):
        try:
            blob, manifest = lower_ex(module(name), XSDK_REGISTERS, optimize)
        except LowerError as error:
            print(f"  FAIL {name}, optimiser {'on' if optimize else 'off'}: refused: {error}")
            return False
        constants = push_constants(name, push) if push else {}
        constants.update({entry[0]: list(entry[1]) for entry in manifest if len(entry) == 2})
        exports = simulate.run(blob, {0: [0.0] * 4}, constants,
                               vertex_fetch=lambda n, fetch, index: attributes[-1 - n]).exports
        failures = [f"export {i} {exports.get(i)}, not {want}" for i, want in wants.items()
                    if i not in exports or differ(exports[i], want)]
        print(f"  {'FAIL' if failures else 'PASS'} {name}, optimiser {'on' if optimize else 'off'}: "
              + (failures[0] if failures else f"{len(wants)} exports"))
        ok = ok and not failures
    return ok


def check_refused(name, reason):
    try:
        lower_ex(module(name), XSDK_REGISTERS)
    except LowerError as error:
        print(f"  {'PASS' if reason in str(error) else 'FAIL'} {name}, refused: {error}")
        return reason in str(error)
    print(f"  FAIL {name}: compiled, not refused")
    return False


def main():
    results = [check_all(name, [([U, V], wants)]) for name, wants in PIXEL.items()]
    results += [check_vertex(name, [V, U], wants) for name, wants in VERTEX.items()]
    results += [check_vertex(name, [V], wants) for name, wants in POSITION.items()]
    finish(results + [check_refused(name, reason) for name, reason in REFUSED.items()])


if __name__ == "__main__":
    main()
