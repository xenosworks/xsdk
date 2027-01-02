# Flat inputs and the blend codes, the console run

Two consoles, 2027-01-01, both on the 17559 retail kernel and every title run from a USB stick:

- `Y1/`: a Xenon with a DD1 CPU and a fixed Y1 GPU, running FreeBoot's patches as an RGH does.
- `Oban/`: a retail Winchester (Oban XCGPU), softmodded with FreeMyXe.

**Flat inputs** (tests/test_flat.c, samples/accuracy's `flat`) do the same on both:

- `xsdk_test.log`: every `flat:` check passes. Each triangle of a list, a strip and a fan is its first corner's colour;
  a fan's first is the one after the corner all share.
- `xsdk_test_flat_ignored.log`, every input blended as before: the four checks that the break is to fail do.
- `flat_before.log` and `flat_after.log`: the halves differ over 48.3%, 48.1% and 48.0% before, and 0.0% after.

**Blend codes** (`two_colours.log`, samples/accuracy's `two_colours`): no code reads the second colour on either, and
none stopped the GPU. The 15 codes Xenia names do as named, and with 2, 3 and 17 gave the same shares on both consoles
to the last digit. 18 to 31 differ between them (docs/HARDWARE.md, "Flat inputs, and the blend codes without a name").

**xsdk_test's other failures,** outside this work: the same 8 on the Oban as in results/2027-01-01-gpu-accuracy, and on
the Y1 those and two more, `sysconf` and `fsync`, whose sockets weren't made: "marking it insecure failed: 10013". So
702 passed and 8 failed on the Oban, 700 and 10 on the Y1.
