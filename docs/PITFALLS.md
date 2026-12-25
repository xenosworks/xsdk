# Pitfalls

What breaks a title on the console and not on a PC, or not in Xenia. Each gives what it looks like, what to do, and
where the evidence is; docs/HARDWARE.md is cited by section.

## Big-endian data

- **Looks like:** numbers, colours and coordinates from files or tables made on a PC come out scrambled.
- **Do:** read and write PC data a byte at a time or swap it (`__builtin_bswap16`, `32`, `64`); data the console
  writes for itself needs nothing. Code with a byte-order switch is built big-endian, and its swaps checked: a port's
  swap that runs whatever the host is turns the console's data around.
- **Evidence:** the `.xex` is PowerPC big-endian, machine 0x01F2 (SCOPE.md, section 2.2); the GPU takes big-endian
  words as the CPU wrote them ("Constants loaded from memory go in groups of 4 too"), and audio big-endian floats
  ("Runtime, milestone 2"); Dusklight's swaps that ran on any host (vulkan4xenon:docs/ROADMAP.md, "Milestone 9:
  Dusklight on Aurora's null backend").

## Plain stores to GPU memory

- **Looks like:** the title dies at a 64-bit store (`std`) into memory from `xsdk_gpu_alloc`, and its log just stops.
- **Do:** write GPU memory through `volatile uint32_t *` stores, a word at a time, as the samples do, or copy into it
  with `memcpy`, xsdk's, which keeps to the stores it takes. GCC merges plain stores into 64-bit ones, and one that
  isn't 8-byte aligned faults in write-combined memory. VMX `vec_st` to an address checked 16-byte aligned is fine.
- **Evidence:** "A ring without VdInitializeEngines"; "Copies into write-combined and cached memory"; "The SDK's
  memcpy, milestone 20".

## Writes the GPU doesn't see

- **Looks like:** a draw shows what the memory held before: last time's vertices or colours, now and then.
- **Do:** after the CPU writes vertices, indices or texels, `xsdk_texture_upload`'s included, call
  `xsdk_gpu_invalidate` over them before the draws that read them; and don't rewrite memory a queued draw may still
  read, waiting for its fence first, as samples/triangle does.
- **Evidence:** "The pacing modes pace, but small vertex invalidates don't take"; "Fewer dwords a draw, milestone 19".

## Constants in groups of four

- **Looks like:** the GPU hangs at the first draw: `xsdk_gpu_wait` and `xsdk_present_begin` return 0xC00000B5,
  `STATUS_IO_TIMEOUT`, and the screen stops.
- **Do:** set float constants through `xsdk_gpu_set_vertex_constants` and `xsdk_gpu_set_pixel_constants`, which write
  whole groups of 4. Constants the GPU loads from memory (`xsdk_gpu_load_*_constants`) go in whole groups of 4, from a
  multiple of 4, from 64-byte aligned memory, and a group loaded isn't also set. Pixel constants 252 to 255 are xsdk's.
- **Evidence:** "Shader constants: partial writes hang the GPU, libxenon's whole blocks don't"; "Float constants go in
  groups of 4"; "Constants loaded from memory go in groups of 4 too"; `include/xsdk/gpu.h`.

## 64 KiB GPU allocations

- **Looks like:** GPU memory runs out long before the sizes asked for add up to it.
- **Do:** each `xsdk_gpu_alloc` takes whole 64 KiB pages, so allocate a few large blocks and place small buffers in
  them; shaders' microcode already shares pages. A block starts on a 64 KiB page; start each vertex stream and index
  list in it on 4 bytes, each texture on 4 KB and constants the GPU loads on 64 bytes. A vertex stream at an address
  off 4 bytes is read, without a word, from the dword below it. docs/GUIDE.md, "Memory the GPU reads", has the rules.
- **Evidence:** src/gpu.c, `allocate`; "Shaders' microcode in shared pages, milestone 25", where 201 shaders took
  3,216 of the kernel's 4 KB pages at an allocation each, and 16 sharing them; TODO.md, "Small GPU allocations other
  than shaders"; for the boundaries, xenia:src/xenia/gpu/xenos.h:1113-1134 and "Indexed draws and topologies,
  milestone 12".

## A mutex locked after it's freed

- **Looks like:** a crash some time later in `free` or `malloc` (`_free_r`), far from the bug.
- **Do:** destroy a mutex, and free the memory holding it, only once no thread can lock it again: join or wake and
  stop the threads first. A `pthread_mutex_t` points to a critical section made at its first lock, and once its memory
  is freed the lock takes newlib's free-list link for that pointer. A PC only touches dead memory there.
- **Evidence:** "Dusklight runs the title scene"; TODO.md, "Mutexes holding their critical section".

## Sleeps that take twice as long

- **Looks like:** a loop paced with 1 ms sleeps runs at half the speed meant; short timeouts last longer.
- **Do:** a sleep takes up to a millisecond more than asked: 1 ms took 1.84 to 2.00 ms, and 2 ms 2.05 to 3.00 ms.
  Pace frames with `xsdk_present_begin`, wait for the GPU with fences, and keep sleeps for waits where a millisecond
  more doesn't matter. `xsdk_gpu_set_wait_spin` has fence waits spin instead.
- **Evidence:** "Sleeps, write speeds, and a set-up that wouldn't run from a cached stream"; "SDL's drivers and the
  fixed clocks on the console"; "Fence waits, and drawing after a resolve, milestone 34".

## Open files can't be removed or renamed

- **Looks like:** removing or renaming a file or folder that's open fails, `EBUSY` from the kernel's 0xC0000043, a
  sharing violation; `std::filesystem::remove_all` fails on a folder holding folders. Opening a file again while it's
  open, to read or to write, works. Xenia allows all of it.
- **Do:** close a file or folder before removing or renaming it; remove nested folders from the inside out, closing
  each first.
- **Evidence:** "The log, read while it's open, milestone 27"; tests/test_files.c, "open: a file opens twice, to
  write and to read"; TODO.md, "A folder removed while it's open".

## Absolute POSIX paths

- **Looks like:** `/data/level1.bin` isn't found, though `data/level1.bin` sits beside the `.xex`.
- **Do:** use paths relative to the title's folder, `game:\`, which is the current directory at start, or name the
  drive, `game:/data/level1.bin`. A path starting with `/` goes to the kernel as a device path, such as
  `\Device\Harddisk0\Partition1\...`.
- **Evidence:** src/path.c; docs/PARITY.md, "Files, drives and storage".

## xost's GLSL subset

- **Looks like:** the build stops with `xost didn't compile it (refused): ...`, or worse, a shader that builds gives
  wrong values: `sin` and `cos` far from -pi to pi, `atan` past -1 to 1, integer division of negative numbers, and
  `mod` at some exact multiples, such as `mod(3.0, 3.0)` giving 3.
- **Do:** keep to what xost lowers: no bitwise operations or `switch` cases falling through; angles reduced to -pi to
  pi first; loops with at most 255 passes; at most 64 registers a shader. docs/GUIDE.md, "Shaders and their constants",
  says what else the build takes.
- **Evidence:** xenos-toolchain/docs/xsc.md, "Approximate builtins", "Register budget" and "Not yet / out of scope".

## Floats at unaligned addresses

- **Looks like:** an alignment exception at `lfs` or `lfd` reading a float out of a packed struct or a byte stream.
- **Do:** nothing, built with xsdk's GCC: it moves floats through integer registers where it can't tell they're
  aligned. Code built by another compiler, or assembly, must keep float loads aligned.
- **Evidence:** "Dusklight runs the title scene"; "Floats at any address, milestone 23".

## Colours in an enum

- **Looks like:** a check that can't fail, or geometry thrown off screen, where a negated or subtracted size meets a
  float: `-CELL_HEIGHT / 360.0f` comes out about 1.2e7.
- **Do:** keep 32-bit colours and other values past INT_MAX out of an enum of sizes, as `static const uint32_t`. GCC
  gives an enum holding such a value an unsigned type, every constant in it with it, so a negated member wraps.
- **Evidence:** results/2026-10-20-milestone-50/README.md, "The skin check was blind, and is fixed".

## Data held in LR

- **Looks like:** a 64-bit value comes back with its high word zeroed, about once a millisecond.
- **Do:** nothing, built with xsdk's GCC, which keeps LR to 32-bit values; assembly mustn't park data in LR.
- **Evidence:** "The console keeps only LR's low word across an interrupt".

## 64-bit values tested by their low word

- **Looks like:** a 64-bit value that isn't zero is taken for zero, where its low word is: `1.0`'s bits, or a size
  that's a multiple of 4 GB. Titles run in 32-bit mode, where an instruction's record form (`mr.`, `or.`, `rldicl.`)
  compares only the result's low word with zero, though the registers hold 64 bits. A value's sign goes wrong the
  same way, taken from bit 31.
- **Do:** nothing, built with xsdk's GCC since 2026-12-25: it tests a 64-bit value with `cmpdi`, which compares all of
  it in either mode, and the Makefile refuses a toolchain that doesn't. Rebuild objects and libraries made with an
  older one. Assembly mustn't use a record form on a 64-bit value.
- **Evidence:** "Counted loops end in bdnz, milestone 52", for the mode; Xenia's record forms compare the low word too
  (xenia:src/xenia/cpu/ppc/ppc_hir_builder.cc:391-393). GCC 15.3's own rule is that a record form compares a
  pointer's size (gcc:config/rs6000/rs6000.md:512-514), which its pattern for `mr.` broke (gcc-xsdk.patch). The
  toolchain before it, `~/xsdk-gcc-pre-dot`, built 9 such tests into libxsdk.a, and one of them could go wrong: the
  exFAT driver would skip zeroing a gap of an exact multiple of 4 GB that a write past a file's end leaves
  (src/exfat.c, `transfer`), read in the code, not seen happen. xsdk_test's "64-bit values" check fails built with it
  and passes with this one, in Xenia; not yet run on the console.

## Vector lanes sent through the stack

- **Looks like:** vector code far slower than its instructions add up to. No path leads from Xenon's integer or float
  registers to its vector registers but a store and a load of the same bytes, and such a load waits for the store.
- **Do:** build with xsdk's GCC, which since 2026-12-25 keeps on the vector side what can stay there: `vec_splat` of any
  type, `vec_splats` and `vec_insert` of a value in memory, and a lane stored to memory. The Makefile refuses a
  toolchain that doesn't. What crosses still, once each: `vec_splats` and `vec_insert` of a value in a register,
  `vec_extract` to one, a vector built from four floats, and `/` on vectors, which is four scalar divides. Convert and
  divide whole vectors (`vec_ctf`, `vec_cts`, `vec_re` with a Newton step), and store all lanes before reading any.
- **Evidence:** GCC 15.3 folds `vec_splat` to a vector built from one lane read four times
  (gcc:config/rs6000/rs6000-builtin.cc, "Flavors of vec_splat"), and turns it back into `vspltw` only where no cast
  hides the vector's type, so for `vector int` and not for `vector float`: it came out as `stvx`, `lwz`, `stw`, `lvewx`
  and `vspltw`. A store and a load of the same word took 48 clocks on the console (docs/HARDWARE.md, "Byte-reversed
  loads and stores cost what plain ones do"). The lanes were read in the compiler's output and checked in Xenia; the
  gain isn't measured on the console.

## Stack overflows

- **Looks like:** the console hangs and needs restarting; the log just stops.
- **Do:** keep big arrays off the stack, `static` or on the heap; the main thread and others get 1 MB unless they ask
  for more.
- **Evidence:** "How the kernel hands a title its faults, milestone 40's probe"; "The kernel's calls into a title
  keep its registers" and "What the kernel leaves a title", for the 1 MB.

## Ending under the Guide

- **Looks like:** a title that ends by itself while the Guide is open hangs as it ends.
- **Do:** end on a button the title reads, as the samples end on Back, which XAM keeps from the title while the Guide
  is open. Leaving through the Guide's Xbox Home is fine.
- **Evidence:** "The Guide, milestone 37"; TODO.md, "The Guide, beyond milestone 37".

## Xenia's differences

- **Looks like:** a check that passes in Xenia fails on the console, or the other way round.
- **Do:** take Xenia as a crash and smoke check only, and the console's log as the answer. docs/GETTING_STARTED.md,
  "Xenia, as a smoke check", lists what Xenia gets wrong, among them the instructions it skips without a word, which
  each build's `xenia_scan` lines name by function.
- **Evidence:** CODE_GUIDELINES.md, section 12, and the Xenia sources each item there names.
