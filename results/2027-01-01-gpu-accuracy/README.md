# GPU accuracy, the console run

A retail Winchester (Oban XCGPU), softmodded with FreeMyXe, 2027-01-01, every title run from a USB stick. What was being
tested: the shader compiler's fixes, and the SDK's for shaders changed in memory and for refused vertex layouts and
texture moves. The demos are samples/accuracy's. They were also tried on a Xenon with a DD1 CPU and a fixed Y1 GPU,
running FreeBoot's patches as an RGH does: the same by eye; no logs from it are here. Both ran the 17559 retail kernel.

- `xsdk_test.log`: 690 passed, 8 failed. All the shader compiler, `rejected patches:` and `stale shaders:` checks pass.
  The 8 are outside this work: no `net_host.txt` (1), no hard disk found to save to (4, 0x0000048F), and three file
  checks run from the stick, a log line's 4188 us, `utime` and `chmod`.
- `xsdk_test_stale_shaders.log`, the GPU not told of changed shaders: the same 8, and the three checks that the break is
  to fail, each drawing **the old code in 8 rounds of 8**.
- `xsdk_test_rejected_patches.log`: the same 8, and the three checks that the break is to fail.
- `demos/`: each `_after` title's halves differ over 0.0% at all three frames. Each `_before` title's differ, but for
  `stale_vertex` and `stale_pixel`, which drew right: they set the vertex buffer between the draws, and that makes the
  GPU load the shader again.
- `stale_demos/`: the three stale shader demos as rewritten after that run, drawing both times from one vertex buffer set
  once. Each `_before` title drew the old code: the halves differ over 5.0% in `stale_vertex` and `stale_recorded`, and
  18.3%, 6.9% and 16.2% in `stale_pixel`. Each `_after` title's differ over 0.0%.
