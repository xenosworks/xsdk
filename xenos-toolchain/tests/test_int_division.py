#!/usr/bin/env python3
"""Integer / and % are exact while the dividend is under 1.4 million, whatever the divisor and the signs
(xsdk:src/xsc_lower.c, int_divide; docs/xsc.md, "Integer division"). The quotient was trunc(a * rcp(b) + 1/1024):
2047 / 2048 gave 1, and -6 / 3 gave -1. It read the divisor from w too, which an int input doesn't fill.

vk_int_division.frag divides by a computed int and by constants, and vk_int_division_inputs.frag one int input by
another, on xdis/simulate.py, the optimiser off and on, for dividends on and either side of each divisor's multiples.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

from test_scalar_lanes import check_all, finish  # noqa: E402

DIVISORS = (1, 2, 3, 5, 7, 10, 41, 255, 1000, 1023, 1024, 1025, 2048, 4096, 65535, 65536)
MULTIPLES = (0, 1, 2, 3, 7, 49, 1000, 20000)
LARGEST = 1 << 20


def divide(a, b):
    """The quotient and remainder of the division that truncates."""
    q = abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1)
    return [float(q), float(a - b * q)]


def main():
    pairs = [(sign * a, side * b) for b in DIVISORS for m in MULTIPLES for a in (b * m - 1, b * m, b * m + 1)
             if 0 <= a <= LARGEST for sign, side in ((1, 1), (-1, 1), (1, -1))]
    print(f"  {len(pairs)} pairs")
    computed = [([[a, b, 0.0, 0.0]], {0: divide(a, b) + divide(a, 7),
                                      1: divide(a, -3) + [divide(a, 1000)[0], divide(a, 1024)[1]]}) for a, b in pairs]
    # A scalar input is held in x; what the rest of its register holds is anything.
    inputs = [([[a, 7.0, -9.0, 0.5], [b, 3.0, 5.0, 0.0]], {0: divide(a, b) + [divide(a, 3)[0], 1.0]})
              for a, b in pairs[::7]]
    finish([check_all("vk_int_division.frag", computed, tolerance=0.0),
            check_all("vk_int_division_inputs.frag", inputs, tolerance=0.0)])


if __name__ == "__main__":
    main()
