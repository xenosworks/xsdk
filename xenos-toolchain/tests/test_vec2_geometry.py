#!/usr/bin/env python3
"""length, distance, normalize, reflect and refract of a vec2 count its x and y alone, and a float's its one value
(xsdk:src/xsc_lower.c, xsdk_xsc_emit_dot). All but a vec3's took dp4, so a vec2's added whatever its register held in z
and w, and a float's its value four times: length(vec2(3, 4)) of an input that goes on (7, 7) gave 11.09, and
length(3.0) 6. dot() was put right first (tests/test_dot2.py).

vk_vec2_length.frag and vk_vec2_reflect.frag take them of inputs whose z and w are large and of computed vec2s, on
xdis/simulate.py, the optimiser off and on; a refraction past the critical angle is zero.
"""
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import check_all, finish  # noqa: E402

U = [3.0, 4.0, 7.0, -24.0]
V = [1.5, 1.0, 9.0, -5.0]
K = [5.0, 12.0, 100.0, 100.0]


def normalize(v):
    return [c / math.hypot(*v) for c in v]


def reflect(i, n):
    d = sum(a * b for a, b in zip(i, n))
    return [a - 2.0 * d * b for a, b in zip(i, n)]


def refract(i, n, eta):
    d = sum(a * b for a, b in zip(i, n))
    k = 1.0 - eta * eta * (1.0 - d * d)
    return [eta * a - (eta * d + math.sqrt(k)) * b for a, b in zip(i, n)] if k >= 0.0 else [0.0] * len(i)


def main():
    a, b = U[:2], V[:2]
    c = [p + q for p, q in zip(a, b)]
    lengths = check_all("vk_vec2_length.frag", [([U, V], {
        0: [5.0, math.dist(a, b), 3.0, 1.5],
        1: normalize(a) + normalize(c),
        2: [math.hypot(*c), math.dist(a, b), 1.0, 1.0],
        3: [25.0, math.hypot(*U[:3]), math.hypot(*U), 13.0],
    })], [K])
    cases = []
    for u, v in ((U, V), ([0.6, -0.8, 5.0, 5.0], [0.0, 2.0, 6.0, 6.0]), ([0.8, -0.6, 5.0, 5.0], [0.0, 2.0, 6.0, 6.0])):
        i, n = u[:2], [0.5 * v[0], 0.5 * v[1]]
        cases.append(([u, v], {
            0: reflect(i, n) + reflect(i[:1], n[1:]) + reflect(i[1:], i[1:]),
            1: refract(i, n, 0.75) + refract(i[:1], n[1:], 0.75) + refract(i, n[::-1], 4.0)[:1],
        }))
    finish([lengths, check_all("vk_vec2_reflect.frag", cases)])


if __name__ == "__main__":
    main()
