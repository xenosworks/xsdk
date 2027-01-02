#!/usr/bin/env python3
"""A local an if/else assigns is what the arm taken gave it, wherever it's read (xsdk:src/xsc_lower_fragment.c,
plan_selection). The constant folds read a local's last store, the else arm's, so where that arm held a constant the
local folded to it: (u.x > 0.0 ? u.z : 60.0) * 2.0 was always 120, a mix's weight always 1 and an array's index always
the else arm's.

vk_merged_local.frag, vk_merged_weight.frag, vk_merged_scale.frag, vk_merged_int.frag, vk_merged_array.frag and
vk_merged_long_array.frag read one each way on xdis/simulate.py, the optimiser off and on, for a pixel in each arm.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import check_all, finish  # noqa: E402

INPUTS = ([0.5, 0.25, 3.0, 1.0], [-0.5, 0.25, 3.0, 1.0])
K = [[10.0 * i] * 4 for i in range(4)]


def main():
    cases = {name: [] for name in ("local", "weight", "scale", "int", "array", "long_array")}
    for u in INPUTS:
        x, y, z, w = u
        taken = x > 0
        h = z if taken else 60.0
        cases["local"].append(([u], {0: [h * 2.0, min(h, 50.0), max(h, 10.0), h - 60.0],
                                     1: [float(h == 60.0), min(h, 55.0), h / 60.0, h], 2: [c * h for c in u]}))
        weight = y if taken else 1.0
        cases["weight"].append(([u], {0: [a + (b - a) * weight for a, b in zip(u, u[::-1])]}))
        cases["scale"].append(([u], {0: [c * (y if taken else 0.0) + 0.25 for c in u]}))
        n = int(z) if taken else 2
        cases["int"].append(([u], {0: [n, n * 3 + 1, float(n == 2), K[n][0]]}))
        cases["array"].append(([u], {0: [1.0, 2.0, 3.0, 1.0] if taken else [6.0, 7.0, 8.0, 1.0]}))
        cases["long_array"].append(([u], {0: [1.0, 2.0, 3.0, 5.0] if taken else [6.0, 7.0, 8.0, 10.0]}))
    finish([check_all(f"vk_merged_{name}.frag", c, K if name == "int" else ()) for name, c in cases.items()])


if __name__ == "__main__":
    main()
