#!/usr/bin/env python3
"""gl_Position stored and read back before the next store (xsdk:src/xsc_lower_vertex.c, read_back_position).

vk_skia_rtadjust.vert.spv is the vertex shader Skia's Ganesh made on Vulkan for a filled rectangle (Skia 119's SkSL to
SPIR-V): it stores float4(position, 0, 1) in sk_Position, then SkSL's appended fix-up reads sk_Position back through
the per-vertex block and stores sk_Position = float4(pos.xy * sk_RTAdjust.xz + pos.ww * sk_RTAdjust.yw, 0, pos.w).
sk_RTAdjust is a push constant. Each load reads the store before it in the same block, so the shader compiles (xost refused it before, "cannot resolve
scalar"), and the simulator must export the fix-up's position for a vertex and an sk_RTAdjust given.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests"))

import xdis.simulate as simulate  # noqa: E402
import xdis.xenos_ucode as xu  # noqa: E402
from xasm.program import XSDK_REGISTERS  # noqa: E402
from xsc.lower import lower_ex  # noqa: E402
from xsc.resolve import resolve_interface  # noqa: E402
from test_local_stores import check, module  # noqa: E402

NAME = "vk_skia_rtadjust.vert"
OPOS = int(xu.ExportRegister.kVSPosition)
VERTEX = [0.5, -0.25, 7.0, 9.0]
RT_ADJUST = [2.0, -1.0, -3.0, 1.0]


def main():
    blob, manifest = lower_ex(module(NAME), XSDK_REGISTERS)
    push = next(b.reg for b in resolve_interface(module(NAME)).blocks if b.kind == "push")
    constants = {push: RT_ADJUST}
    constants.update({entry[0]: list(entry[1]) for entry in manifest if isinstance(entry[0], int)})
    result = simulate.run(blob, registers={0: [0.0] * 4}, constants=constants,
                          vertex_fetch=lambda n, fetch, index: VERTEX)
    x, y, w = VERTEX[0], VERTEX[1], 1.0
    want = [x * RT_ADJUST[0] + w * RT_ADJUST[1], y * RT_ADJUST[2] + w * RT_ADJUST[3], 0.0, w]
    check(f"{NAME}, the position", result.exports[OPOS], want)
    print("OK")


if __name__ == "__main__":
    main()
