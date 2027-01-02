#!/usr/bin/env python3
"""pow of floats fills all four lanes, as xost keeps a scalar in every lane of its register (xsdk:src/xsc_lower_glsl.c,
power). It wrote a component's result into that component's lane, so a scalar's went into x alone: vec4(pow(x, y)),
colour * pow(x, y) and a Fresnel weight for mix read whatever y, z and w held, a different wrong colour with the
optimiser on.

vk_scalar_pow.frag uses one each way on xdis/simulate.py, the optimiser off and on.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
from test_local_stores import module, push_constants  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import LowerError, lower_ex  # noqa: E402

U = [0.5, 0.25, 0.75, 1.0]


def run(name, inputs, optimize, push=()):
    """The shader's simulator result, inputs its varyings by location and push its push constants."""
    blob, manifest = lower_ex(module(name), XSDK_REGISTERS, optimize)
    constants = push_constants(name, push) if push else {}
    constants.update({entry[0]: list(entry[1]) for entry in manifest if len(entry) == 2})
    return simulate.run(blob, {i: list(v) for i, v in enumerate(inputs)}, constants)


def differ(got, want, tolerance=1e-5):
    """Whether any lane is off by more than tolerance of its value, or of 1 for a smaller one; None is any value."""
    return any(w is not None and not abs(g - w) <= tolerance * max(1.0, abs(w)) for g, w in zip(got, want))


def check_all(name, cases, push=(), tolerance=1e-5):
    """Every case, (inputs, each export's lanes), with the optimiser off and on."""
    ok = True
    for optimize in (False, True):
        failures = []
        for inputs, wants in cases:
            try:
                exports = run(name, inputs, optimize, push).exports
            except LowerError as error:
                failures.append(f"refused: {error}")
                break
            failures += [f"{inputs}: export {i} {exports.get(i)}, not {want}" for i, want in wants.items()
                         if i not in exports or differ(exports[i], want, tolerance)]
        print(f"  {'FAIL' if failures else 'PASS'} {name}, optimiser {'on' if optimize else 'off'}: "
              + (failures[0] if failures else f"{len(cases)} cases"))
        ok = ok and not failures
    return ok


def finish(results):
    if not all(results):
        raise SystemExit("FAILED")
    print("OK")


def main():
    x, y, z, w = U
    p = x ** y
    fresnel = (1.0 - x) ** 5
    finish([check_all("vk_scalar_pow.frag", [([U], {
        0: [p] * 4,
        1: [c * x ** 2.2 for c in U],
        2: [a + (b - a) * fresnel for a, b in zip(U, (w, z, y, x))],
        3: [1.0 - p, p * p, 1.0, 0.75],
    })])])


if __name__ == "__main__":
    main()
