# Guide

xsdk's calls by task, in the order a title makes them, each task with the sample that does it. docs/GETTING_STARTED.md
gets a title built and onto the console, and docs/PITFALLS.md says what breaks one there. The headers in
`include/xsdk/` give every call a line of its own; this page says how they fit together.

- **Statuses:** calls that wrap the kernel return its `NTSTATUS`, which `NT_SUCCESS` tests (`kernel.h`). Log a failure
  with the call's name and the status as `0x%08X`, as the samples do. The C and POSIX calls set `errno` as POSIX says.
- **Threads:** the GPU layer, `gpu.h`, `shader.h`, `present.h`, `splash.h`, `display.h` and `text.h`, holds no locks:
  call it from one thread at a time, the one that draws, called the drawing thread below. `xsdk_gpu_alloc`,
  `xsdk_gpu_free` and `texture.h`, which only allocate and copy, may run on any thread, as may logging, reading
  controllers, writing memory the GPU isn't using, and the C and POSIX calls.
- **Undone by:** what puts the state back, or ends what the call started. The title's exit closes the display and the
  GPU and gives them back to XAM, whatever the title left open (src/exit.c).

## A title's life

[samples/template](../samples/template/main.c), [samples/hello](../samples/hello/main.c)

xsdk's start, `xsdk_start` in `libxsdk.a`, opens the log, sets the console's time zone, runs the static constructors
and calls `main(argc, argv)`, `argv` split from the loader's command line. That holds the `.xex`'s name alone, whoever
launched it, so `argc` is 1 and `argv[0]` the name, such as `hello.xex` (docs/HARDWARE.md, "XAM's sockets and loader,
milestone 56"); a title's arguments travel in launch data (Launching, below). What `main` returns is the exit status;
returning, or `exit`, runs `atexit` handlers and destructors, closes the display and the GPU, logs `exit: status <n>`
and goes back to the dashboard (src/start.c, src/exit.c). A failed `assert` or `abort` logs `exit: signal 6` and ends
the title the same way.

Xbox Home, or the console agent sending the console to the dashboard, ends the title without `exit`: no `atexit`
handler or destructor runs, and what stdio holds unwritten is lost, so a title flushes what it must keep as it goes.
`xsdk_on_terminate(routine)` (`terminate.h`) has a routine run then, on a thread of the console's with every thread of
the title frozen, its file handles closed and `game:` gone. It may take no lock the title's threads could hold and use
no stdio, `malloc` or other newlib state: only raw kernel calls, on device paths such as
`\Device\Harddisk0\Partition1\...`, in well under the 2 s the console gave it. xsdk takes the routine's registration
out once it returns, and at exit, as one left in place froze the console as the next title started (docs/HARDWARE.md,
"Drives, time zones and Xbox Home, milestone 54"; tests/terminate_check.c).

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_splash_show(ms)` | nothing: fades the logo in, holds it `ms` from the start, lets the GPU and the display go | itself | one, before `xsdk_gpu_open` |
| `xsdk_gpu_open()` | the GPU taken from XAM's D3D device, its ring and xsdk's set-up | `xsdk_gpu_close`, or exit | drawing |
| `xsdk_splash_begin()` | the logo up on a 1280x720 display, the GPU open | `xsdk_splash_end`, or `xsdk_present_open` taking the display over, the logo staying until its first frame | drawing |
| `xsdk_present_open(mode, buffers, interval, &w, &h)` | the display at `w` by `h`, 1280x720 in `XSDK_DISPLAY_720P`, scaled to the output; 2 to 4 front buffers, 1280x960 on a 4:3 screen, the frame on rows 128 to 847 between black bars; frames paced to vblank, each shown `interval` vblanks | `xsdk_present_close`, or exit | drawing |
| `xsdk_present_begin(&address, ms)` | the GPU address to resolve the next frame into, once its buffer is off screen; 128 rows into the buffer where letterboxed | `xsdk_present_end` | drawing |
| `xsdk_present_end()` | the frame queued, shown at a vblank once the GPU has finished it | | drawing |
| `xsdk_present_close()` | nothing: waits for the queued frames, closes the display, frees the buffers | | drawing |
| `xsdk_gpu_close()` | nothing: the registers xsdk changed written back, the GPU XAM's again | | drawing |

The frame loop, as samples/hello runs it:

1. read the controller, and leave the loop on Back;
2. `xsdk_present_begin`, which paces the loop: it waits for a buffer to come off screen;
3. draw into eDRAM and resolve into the buffer's address (Textures, render targets and resolves, below);
4. `xsdk_present_end`.

`xsdk_present_begin` fails, `0xC00000B5`, when no buffer comes off screen in time: the GPU has hung, as it does on a
broken command (docs/PITFALLS.md). `XSDK_DISPLAY_720P` gives 1280x720, but the kernel's 640x480 on an interlaced
output, so a title draws at the size `xsdk_present_open` returns. While the Guide is open, XAM draws each frame under it
by itself, `xsdk_present_stats`'s `system_frames` counting them, and keeps Back from the title (docs/HARDWARE.md, "The
Guide, milestone 37"). `xsdk_present_stats` and `xsdk_gpu_stats` count flips, missed vblanks and the ring's waits, to
measure a title by. `display.h` is the display without the pacing, for a title that shows buffers itself.

On a 4:3 screen the frame is letterboxed: each front buffer is 1280x960, black but for the 1280x720 frame on rows 128
to 847, and the scaler fills the screen with it, so the frame keeps its shape. The title still draws 1280x720:
`xsdk_present_begin`, `xsdk_present_pixels` and `xsdk_present_buffer_address` give the frame's address, not the
buffer's. `xsdk_display_force_letterbox` is a test hook that letterboxes on any screen, which squashes the picture on
a widescreen one (docs/HARDWARE.md, "Letterboxing, milestone 54 step 5").

## Memory the GPU reads

[samples/triangle](../samples/triangle/main.c), [samples/cube](../samples/cube/main.c)

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_gpu_alloc(bytes)` | write-combined physical memory in whole 64 KiB pages, or `NULL` | `xsdk_gpu_free` | any |
| `xsdk_gpu_address(memory)` | nothing: the address the GPU knows the memory by | | any |
| `xsdk_gpu_invalidate(address, bytes)` | the GPU's vertex and texture caches dropping that memory, before the draws after | | drawing |

- **Write it with volatile 32-bit stores** or xsdk's `memcpy`; never plain stores, which GCC merges into 64-bit ones
  that fault there (docs/PITFALLS.md).
- **Invalidate it after the CPU writes it,** and before the draws that read it. A resolve invalidates what it writes.
- **Don't write what a queued draw still reads.** `xsdk_gpu_fence` submits what's queued and returns a fence's
  number, and `xsdk_gpu_wait(fence, ms)` waits until the GPU has passed it; `xsdk_gpu_fence_done` asks without waiting.
  A frame's buffer from `xsdk_present_begin` is off screen, so the GPU is done with the frame that last used it.
- **Allocate few, large blocks:** each allocation takes whole 64 KiB pages, and starts on one (src/gpu.c,
  `allocate`).
- **Place buffers in a block on these boundaries:**
  - **a vertex stream on 4 bytes,** as its fetch constant holds the address in dwords, the low 2 bits being the
    constant's type, so an address off 4 bytes is taken as the dword below it, and its size as whole dwords too
    (xenia:src/xenia/gpu/xenos.h:1113-1126; libxenon:drivers/xenos/xe.c:1181-1185). Strides and element offsets are
    whole dwords, a stride up to 255 of them, which `xsdk_shader_set_vertex_layout` checks
    (xenia:src/xenia/gpu/ucode.h:737-742). The console draws streams 144 bytes apart in one block
    (tests/test_anisotropy.c; docs/HARDWARE.md, "Anisotropic filtering, milestone 33").
  - **an index list on 4 bytes:** 16-bit indices need 2 and 32-bit ones 4, which `xsdk_gpu_draw_indexed` asserts
    (xenia:src/xenia/gpu/command_processor.cc:1338-1342), and the console drew lists of both, each starting on 4 bytes
    of one block (tests/test_indexed.c; docs/HARDWARE.md, "Indexed draws and topologies, milestone 12").
  - **a texture on 4 KB,** for `xsdk_texture_attach` (`texture.h`; xenia:src/xenia/gpu/xenos.h:1129-1134), and
    constants the GPU loads on 64 bytes (Shaders and their constants, below).
- **Reading it back is slow,** as the CPU doesn't cache it; read only what's needed.

Memory only the CPU uses comes from `malloc`, whose heap can grow into all the memory the title has free
(docs/HARDWARE.md, "The heap reserves the title's free memory"). Every block `malloc`, `calloc`, `realloc` and `new`
return is 16-byte aligned, as VMX loads and stores need: `lvx` and `stvx` drop an address's low 4 bits, so a vector
8 bytes off lands 8 bytes low, with no fault (tools/toolchain/newlib-xsdk.patch; tests/test_memory.c). For more,
ask `aligned_alloc`, `posix_memalign` or `memalign`, which `free` takes back.

## Vector code

[include/xsdk/vmx128.h](../include/xsdk/vmx128.h), [tests/test_vector.c](../tests/test_vector.c)

GCC's `altivec.h` gives VMX on v0 to v31. Two things reach what Xenon adds to it, VMX128:
- **`xsdk/vmx128.h`,** a function for each instruction VMX has no like of: dot products, a multiply, words permuted or
  inserted by numbers in the instruction, and Direct3D's packed formats.
- **`-mvmx128`,** GCC's own use of three of them: `a * b` on `vector float` as `vmulfp128`, and `__builtin_shuffle` or
  `vec_insert` of whole words as `vpermwi128` or `vrlimi128` where one does it, with no selector to load. It's off
  unless given, so code built without it still runs on other processors with VMX, such as QEMU's 970.

GCC allocates v0 to v31 only. Assembly reaches the rest: the assembler takes all 128 registers and VMX128's
instructions in every file GCC gives it, and `objdump -d` shows them in every xsdk object. Assembly may use v32 to v63
freely and must keep v64 to v127 (SCOPE.md, "Registers kept"). What costs time in vector code is in docs/PITFALLS.md,
"Vector lanes sent through the stack".

## Shaders and their constants

[samples/triangle](../samples/triangle/main.c), [samples/cube](../samples/cube/main.c), HLSL in
[tests/cmake](../tests/cmake/cmake_check.cpp)

Shaders are GLSL 4.50 for Vulkan, or shader model 3 HLSL as D3D9 ports bring it, compiled when the title builds. In
its `CMakeLists.txt`:

```
xsdk_add_shaders(title cube.vert cube.frag)
```

That runs `tools/build_shaders.py` into `title_shaders.h` in the build folder: each `.vert` and `.frag`, and each
`<name>_vs.hlsl` and `<name>_ps.hlsl`, through glslang to SPIR-V, the HLSL through glslang-xenon with the flags
xenos-toolchain/docs/xsc.md, "HLSL", gives (docs/GETTING_STARTED.md, section 4), then through xost's compiler at xsdk's
register split, optimised. The header takes the target's name, the first argument, and what's in it takes the files'
names. Once a target; a target's shaders, GLSL and HLSL, go in the one call. The header holds, for each file:
- `cube_vert`, an `XsdkBuiltShader`: its container, for `xsdk_shader_load`, its stage and its literals; `quad_ps.hlsl`
  gives `quad_ps_hlsl`;
- an enum of where its resources landed: `CUBE_VERT_PUSH`, the first float constant of its push constants, and
  `CUBE_VERT_PUSH_REGISTERS`, how many; `CUBE_VERT_UNIFORM_<set>_<binding>` and its `_REGISTERS` for a uniform block;
  `CUBE_FRAG_SAMPLER_<set>_<binding>`, a sampler's texture fetch constant;
- `xsdk_built_shader_set_literals`, which sets a shader's literals: the constants xost reads its numbers from, as
  Xenos has no immediates (xenos-toolchain/docs/xsc.md, "Literal constant pool").

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_shader_load(&shader, container, bytes)` | the microcode in GPU memory, in shared pages | `xsdk_shader_free` | drawing |
| `xsdk_shader_set_vertex_layout(&shader, elements, count, strides)` | the vertex shader's fetches patched for the layout | another layout; not while the shader may run | drawing |
| `xsdk_gpu_set_shaders(&vertex, &pixel)` | both shaders, for the draws after | the next set, or a resolve | drawing |
| `xsdk_built_shader_set_literals(&built)` | the shader's literals in its stage's constants | constants set over them | drawing |
| `xsdk_gpu_set_vertex_constants(first, floats, count)`, `xsdk_gpu_set_pixel_constants` | `count` float constants from `first`, 4 floats each, for the draws after | the next set of them; a resolve keeps them | drawing |
| `xsdk_gpu_set_vertices(stream, address, bytes)` | the vertex stream, for the draws after | the next set | drawing |
| `xsdk_gpu_draw(primitive, count)`, `xsdk_gpu_draw_indexed(primitive, address, count, indices_32_bit)` | the draw queued | | drawing |

- **Vertex inputs by location:** 0 is `XSDK_USAGE_POSITION`, 1 `XSDK_USAGE_COLOR`, 2 `XSDK_USAGE_TEXCOORD` index 0, 3
  `TEXCOORD` index 1 and so on; each `XsdkVertexElement` names its format, stream and offset
  (xenos-toolchain/docs/xsc.md, "Interface conventions"). Each location gives its usage alone, so locations can skip,
  0 and 2 without 1 (src/xsc_resolve.c, `resolve_input`). An input the shader never uses has no fetch, and its element
  is ignored.
- **Push constants and uniform blocks** take consecutive float constants, push constants first, then the blocks by set
  and binding: a member at byte `o` of a block at constant `b` is in `b + o / 16`, std140's layout. A `mat4` is
  column-major, a column a constant, so a C array of 16 floats, column after column, goes in as it is. Each stage has
  256 float constants of its own; the pixel shader's 252 to 255 are xsdk's.
- **Literals** sit after the blocks. Set a shader's after each `xsdk_gpu_set_shaders`, as another shader's literals may
  use the same constants.
- **Samplers** take texture fetch constants from 0 in each stage, by set and binding; a vertex shader that samples
  moves its own with `xsdk_shader_move_textures` so both stages fit.
- **HLSL's constants by name,** as a D3D9 port binds them (docs/scope/50-hlsl.md, step 6):
  `xsdk_shader_constant(&shader, "LightColor", XSDK_SHADER_FLOAT, &c)` (`shader.h`) reads the container's table and
  gives `c.index`, the first float constant, `c.count` and the rows, columns and elements. `register(cN)` is cN, and
  `register(sN)` fetch constant N, so `SetTexture(N)` is `xsdk_gpu_set_texture(N, ...)`. Find bools and ints by name
  and set each in every set the table names it in: a bool a pixel shader's if reads in execs of its own is a boolean
  constant, `XSDK_SHADER_BOOL`, bit `c.index % 32` of word `c.index / 32` for `xsdk_gpu_set_bool_constants`; an int a
  loop counts a loop constant, `XSDK_SHADER_INT`, set to `xsdk_gpu_loop_constant(n, 0, 1)`; either read as a value a
  float constant, 1.0 or 0.0 for a bool. A bool's `register(bN)` makes its boolean constant 128 + N, where
  `SetPixelShaderConstantB(N)` puts it, and an int's `register(iN)` its loop constant 16 + N in a pixel shader and N
  in a vertex shader; Khronos's glslang drops `b#` and `i#`, glslang-xenon keeps them.
- **Indices** are big-endian, as the CPU writes them, 16 bits each unless `indices_32_bit`, up to 65535 a draw.
- **Constants the GPU loads from memory,** `xsdk_gpu_load_vertex_constants` and `xsdk_gpu_load_pixel_constants`, go in
  whole groups of 4 from a multiple of 4, from 64-byte aligned memory; a group loaded isn't also set. The boolean and
  loop constants are set all together (`xsdk_gpu_set_bool_constants`, `xsdk_gpu_set_loop_constants`).
- **What the build takes:** xost's subset of GLSL (xenos-toolchain/docs/xsc.md; docs/PITFALLS.md, "xost's GLSL
  subset"), and of HLSL (xsc.md, "HLSL", names what it refuses). It stops with xost's reason for a shader it refuses,
  as in `bits.frag: xost didn't compile it (refused): v1 fragment: unsupported integer op BitwiseAnd`. It also stops
  for a shader needing a constant it doesn't write yet, a GLSL loop a uniform counts, a loop whose count is data, or a
  clip plane: give such a loop a constant count, which xost unrolls. An HLSL loop an int counts needs nothing more: the
  title sets the int.

`xsdk_xsc_compile` (`xsc.h`) is the same compiler in the title, for SPIR-V that arrives at run time; any thread may
call it. Instanced draws (`xsdk_gpu_draw_instanced`), depth, stencil, blending, culling, the viewport and the scissor
are in `gpu.h`, each a state computed once (`xsdk_gpu_depth_stencil_state` and the rest) and set for the draws after.

## Textures, render targets and resolves

[samples/cube](../samples/cube/main.c), [samples/hello](../samples/hello/main.c)

eDRAM holds what the GPU draws into: a colour target and its depth. Nothing reaches memory, the screen or a texture
until a resolve copies it out, and the resolve then clears eDRAM for the next frame.

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_texture_create(&texture, format, w, h, levels, tiled)` | the texture's layout and its memory | `xsdk_texture_free` | any |
| `xsdk_texture_upload(&texture, level, data, row_bytes)` | a level's texels copied in, in the CPU's byte order | another upload; invalidate it after | any, while the GPU doesn't read it |
| `xsdk_texture_sampler_state(&state, &sampler)` | nothing: the sampler's half of the fetch constant | | any |
| `xsdk_gpu_set_texture(slot, &texture, &state)` | texture fetch constant `slot` for the draws after | the next set; a resolve takes slot 0 | drawing |
| `xsdk_gpu_set_target(w, h)` | the colour target, its depth after it in eDRAM, a viewport over it; no depth test, blending, culling, scissor or clip planes | a resolve | drawing |
| `xsdk_gpu_set_depth_stencil(&state)` | the depth and stencil test, for the draws after | `xsdk_gpu_set_target`, a resolve | drawing |
| `xsdk_gpu_set_blend(&state)`, `xsdk_gpu_set_blends(states, count)` | blending and write masks, for the draws after; with `XsdkBlend.alpha_to_coverage`, target 0's alpha also drawing the share of each pixel's samples nearest it, a tie rounding up, so at 1 sample from alpha 1/2 | `xsdk_gpu_set_target`, a resolve | drawing |
| `xsdk_gpu_resolve(address, w, h, clear_argb)` | the colour target copied to `address`, tiled as the display reads it; eDRAM's colour cleared to `clear_argb` and its depth to far | | drawing |
| `xsdk_gpu_resolve_texture(&texture, clear_argb)` | the same into a tiled 32-bit RGBA texture of the target's size | | drawing |
| `xsdk_texture_download_rows(&texture, level, row, rows, data, row_bytes)` | rows copied out, untiled | | any, while the GPU doesn't write it |

- **After a resolve, set everything again:** the target, the depth test, the shaders and their literals, and slot 0's
  texture. Float constants stay. A draw after a resolve before `xsdk_gpu_set_target` stops at an assert.
- **What a frame shows is the clear before it:** a resolve copies eDRAM, then clears it, so the next frame's draws land
  on that clear. The first frame after `xsdk_gpu_open` lands on whatever eDRAM held.
- **A resolve's width is a multiple of 32.** Targets past eDRAM's 10 MiB, such as 1920x1080 with depth, go in tiled
  passes (`xsdk_gpu_begin_tiles`); 2 and 4 samples, several targets and float formats are `xsdk_gpu_set_target_samples`,
  `xsdk_gpu_set_targets` and `xsdk_gpu_set_targets_samples`, which takes 16_16_FLOAT, 16_16_16_16_FLOAT and 32_FLOAT at
  1 sample only.
- **Depth runs from 0, near, to 1, far,** and a resolve clears it to far unless `xsdk_gpu_set_depth_clear` says
  otherwise; `xsdk_gpu_set_resolve_clears` turns either clear off. Clip space is y up, as D3D's.
- **Texture coordinates** run as D3D's: v = 0 is the texture's first row, the one an upload writes first, so a quad
  whose top corners take v = 0 shows it at the top (tests/test_texture.c checks every texel lands so). A point-sampled
  `XSDK_FORMAT_A8R8G8B8` texel drawn without blending reaches the resolved frame exactly as uploaded.
- **Reading a frame back,** as the samples check themselves: the front buffer is laid out as a tiled
  `XSDK_FORMAT_A8R8G8B8` texture of the display's size, so `xsdk_texture_init` and `xsdk_texture_attach` over
  `xsdk_present_pixels(address)` give a texture to download rows from, once the frame's fence has passed. Its words are
  0xBBGGRRAA, B, G, R and A in memory (docs/HARDWARE.md, "A title's buffer on screen").

`texture.h` lists the 24 formats, mipmaps, cube and 3D textures and the sampler's filters and address modes.

## Recordings

[tests/test_replay.c](../tests/test_replay.c)

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_gpu_command_buffer_create(&buffer, dwords)` | GPU memory for the packets | `xsdk_gpu_command_buffer_free`, after a fence past its last run | drawing |
| `xsdk_gpu_record_begin(&buffer)` | GPU calls appending to the buffer instead of the ring | `xsdk_gpu_record_end`, which fails with `0xC0000023` if it outgrew the buffer | drawing |
| `xsdk_gpu_execute(&buffer)` | the recording queued, as often as asked | | drawing |

A recording holds draws and state, with no fences, resolves or executes; it saves the CPU writing the same packets
every frame.

## Text on screen

[tests/test_text.c](../tests/test_text.c)

`text.h` draws X11's misc-fixed 10x20, a public-domain bitmap font: 1,188 glyphs of ASCII, Latin-1, Latin Extended-A,
Greek, Cyrillic, general punctuation, currency, arrows, box drawing, block elements and geometric shapes. The font's
bits and its shaders are in `libxsdk.a`, so a title brings neither, and they link only into titles that draw text.

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_text_open()` | the font's 1024x256 R8 atlas, the text shaders, and a 256 KiB vertex ring with its index list, in GPU memory | `xsdk_text_close`, or exit | drawing, the GPU open |
| `xsdk_text_draw(x, y, scale, argb, utf8)` | the string queued, a draw a string; for the draws after, the text shaders and their literals, vertex stream 0, texture slot 0, vertex and pixel constant 0, blending over what's drawn by `argb`'s alpha, and depth, stencil and culling off | the next set of each | drawing |
| `xsdk_text_measure(utf8, scale, &w, &h)` | nothing: the longest line's width and the lines' height, in pixels | | any |
| `xsdk_text_close()` | nothing: waits for the GPU, then frees what `xsdk_text_open` made | | drawing, before `xsdk_gpu_close` |

- **Pixels from the viewport's top left:** the first cell's top-left corner at (x, y), each cell 10x20 times `scale`,
  1 to 8, point sampled, so text stays sharp. A cell's edges sit half a pixel up and left of its first pixel's centre,
  as xsdk puts pixel centres where D3D9 does (src/text.c), so each of the font's pixels covers whole screen pixels.
- **It keeps the target, the viewport and the scissor,** so `xsdk_gpu_set_scissor` clips text.
- **UTF-8 in:** `'\n'` starts the next line at x; other control characters draw nothing; a code point the font lacks,
  CJK among them, and a malformed byte each draw the font's default glyph, a box.
- **The ring** holds 4,096 glyphs in four blocks of 1,024. Leaving a block queues a fence, and a block is written again
  only once the GPU has passed it, so a string crossing into the next block takes a draw more, and past 3,072 glyphs a
  frame the CPU may wait for the GPU. Text in a recording or a tiled pass stops at an assert, as a recorded draw could
  outlive its block.
- **Format with `snprintf`.** A line of frame time over the frame, between `xsdk_gpu_set_target` and the resolve:

```c
struct timespec now;
clock_gettime(CLOCK_MONOTONIC, &now);
const uint64_t now_us = (uint64_t)now.tv_sec * 1000000 + (uint64_t)now.tv_nsec / 1000;
XsdkPresentStats stats;
xsdk_present_stats(&stats);
char line[64];
snprintf(line, sizeof line, "%.2f ms, %u missed", (now_us - last_us) / 1000.0, (unsigned)stats.missed);
last_us = now_us;
xsdk_text_draw(16, 16, 1, 0xFFFFFFFF, line);
```

Windows, widgets and TrueType text come from Dear ImGui on the GPU layer, in imgui-xenon, whose docs/README-xsdk.md says
how a title adds it.

## Threads and where they run

[samples/sound](../samples/sound/main.c), [samples/sdl3](../samples/sdl3/main.c)

The console has 6 hardware threads, two to each of 3 cores. `pthread_create`, `std::thread` and `xsdk_thread_create`
start a thread on its creator's hardware thread, so every thread a title starts shares the main thread's until placed
(docs/HARDWARE.md, "Threads on all six hardware threads, milestone 26").

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_thread_create_on(&handle, stack_bytes, entry, context, hardware_thread)` | a thread on that hardware thread, 1 MB of stack for 0 | its entry returning; `NtWaitForSingleObjectEx` on the handle waits for it, `NtClose` lets the handle go | any |
| `xsdk_thread_move(hardware_thread)` | the calling thread moved | another move | any |
| `xsdk_thread_place(handle, hardware_thread)` | the thread behind the handle moved; `XSDK_CURRENT_THREAD` selects the caller | another placement | any |
| `xsdk_thread_set_priority(handle, priority, &previous)` | relative base priority request -16..16; kernel may clamp; previous may be NULL | set its old priority | any |
| `xsdk_thread_sleep(ms)`, `nanosleep` | the thread asleep, about a millisecond longer than asked | | any |

- **Two busy threads on one core's two hardware threads** each get about half of it; on two cores, nearly all.
- **Priority requests** accept -16 to 16, with 0 the default. On the tested title thread, -16 and +16 read back
  unchanged; requests -15..-4 read back -3, -3..4 read back unchanged, and 5..15 read back 4
  ([console sweep](../results/2026-10-21-milestone-55-acceptance/m55_check_diagnostics_v2.log)).
  Query the effective value rather than assuming each accepted request is a distinct level.
  `pthread_setschedparam` accepts any policy; the kernel
  supplies relative base priorities rather than POSIX scheduling policies, so `pthread_getschedparam` reports
  `SCHED_OTHER`. A raised busy thread can starve the others on its hardware thread: the probe's +2 worker did 99%
  of the work. Keep audio and render workers bounded and let them block when idle. SDL's audio thread asks for
  TIME_CRITICAL, 16, and polled at that level cost Dusklight 2.5% of its frame rate where it's heaviest
  (docs/HARDWARE.md, "M55 acceptance"); SDL-xenon's driver keeps that request off, and the thread now blocks at +1
  (Audio, below).
- **Borrowed handles:** `xsdk_pthread_handle(thread)` also takes a `std::thread::native_handle()`. Do not close the
  returned handle. It lasts until join or, for a detached thread, until that thread ends; coordinate with its owner.
  Threads not created by pthreads get an owned duplicate on their first `pthread_self()`.
- **POSIX semaphores:** `<semaphore.h>` supplies `sem_init/destroy`, `sem_wait/trywait/timedwait/clockwait`, `sem_post`
  and `sem_getvalue`. Only unnamed, process-local semaphores are supported. `sem_timedwait` uses an absolute realtime
  deadline; `sem_clockwait` accepts `CLOCK_REALTIME` or `CLOCK_MONOTONIC`. A concurrent `sem_getvalue` is a snapshot,
  not a reservation. Stop all users before destroying the semaphore.
- **Windows-style objects:** `kernel.h` declares waits on up to `MAXIMUM_WAIT_OBJECTS` (64), signal-and-wait, clear
  and pulse events, recursive mutants, waitable timers without APCs, and interlocked singly linked lists. Wait-any
  returns `STATUS_WAIT_0 + index`; wait-all can also return a nonzero position. The gated mixed wait returned
  `STATUS_WAIT_0 + 3` when its thread at index 3 ended, while the ready control returned zero
  ([console log](../results/2026-10-21-milestone-55-acceptance/m55_check_diagnostics_v3.log)).
  Abandoned mutants return `STATUS_ABANDONED_WAIT_0`. `NT_SUCCESS` alone does not distinguish a successful wait
  from `STATUS_TIMEOUT`. Zero-initialize an 8-byte-aligned `SLIST_HEADER`.
- **Mutexes, condition variables, read-write locks, `once` and keys** are pthreads', and `std::mutex` and the rest on
  them. Free a mutex only once no thread can lock it again (docs/PITFALLS.md).
- **Atomics** cost by their order: a relaxed `__atomic_fetch_add` 55 ns, acquire or release 70, seq_cst 125, against
  16 ns for a plain increment (docs/HARDWARE.md, "Counted loops end in bdnz, milestone 52"). C++'s `operator++` on a
  `std::atomic` and the `__sync_*` calls are seq_cst, so ask for `memory_order_relaxed` where a counter orders nothing,
  and acquire and release for a flag that hands data over.
- **Callbacks the kernel makes** run on its threads: the audio render driver's on its audio thread, the vblank one,
  xsdk's own, in its interrupt handling. Keep them short.
- **`xsdk_thread_wait_counts`** counts yields and blocking waits, to tell sleeping from spinning.

## Anonymous pages and generated code

`<sys/mman.h>` provides `mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)`.
The result is zeroed private memory, rounded to 4 KB. Address hints are ignored. `munmap` accepts page-aligned
subranges, decommits their pages and releases the reservation after the last mapped page goes away. Holes can be
unmapped again. It manages only reservations made by `mmap`; free `malloc` buffers with `free` and GPU allocations
with `xsdk_gpu_free`. `mprotect` accepts `PROT_NONE`, `PROT_READ`, or `PROT_READ | PROT_WRITE` on committed virtual
pages. Its address must be page-aligned. GPU memory uses the raw `MmSetAddressProtect` API instead.

File-backed, shared and fixed mappings are refused with `ENOTSUP`, as is `PROT_EXEC` in either allocation or
protection. Do not mix raw decommit/recommit calls with a mapping's tracked lifetime.

`NtQueryVirtualMemory(address, &information, 0)` fills `MEMORY_BASIC_INFORMATION` for virtual regions from
`NtAllocateVirtualMemory`, including those backing `mmap`. Pass zero as the third argument; other values and
its meaning are unverified. The console probe covered committed, decommitted/reserved and released/free regions.
Image pages, including title code and `.jit`, return `STATUS_INVALID_PARAMETER` (`0xC000000D`); use
`MmQueryAddressProtect(address)` for their protection flags. See the unchanged
[console query log](../results/2026-10-20-milestone-55/probe_query_memory.log).

The top of newlib's heap now decommits in 64 KB chunks when `free` trims it; live allocations above a freed block
still prevent its return. Use a mapping for a large buffer that must be independently releasable.

Generated code uses the title's executable `.jit` image section. Give it the desired size in an assembly file:

```asm
.section .jit,"awx",@nobits
.balign 0x10000
.skip 0x400000
```

`xsdk_jit_pool(&base, &bytes)` from `<xsdk/jit.h>` returns that pool; with no `.jit` input it returns zero bytes.
The title owns allocation within it. After writing a block, call `xsdk_code_flush(start, bytes)` before running
it or publishing it to another thread. This handles every intersecting 128-byte cache line, including an unaligned
start; zero bytes does nothing. Use cached image memory, not GPU write-combined memory. The linker and packer give
`.jit` its own executable image pages. No runtime executable protection or hypervisor call is involved.

Keep other threads out of a block while rewriting it. After flushing, publish readiness through a release/acquire
handoff (or a lock). Each consumer must execute `__asm__ volatile("isync" : : : "memory")` after observing readiness
and before calling that block, including after a rewrite. The producer's `isync` only synchronizes its own thread;
a C/C++ acquire operation alone is not a portable substitute. See [PowerPC Book II, section 1.8](https://www.ece.lsu.edu/ee4720/doc/ppc_isa_book2.pdf#page=19).

GCC's `__builtin___clear_cache` and libgcc's `__clear_cache` remain ineffective in the installed toolchain until the
cache-flush patch and rebuild tracked in [TODO.md](../TODO.md). Use `xsdk_code_flush` explicitly in the meantime.

## Files and paths

`game:\` is the folder the title was launched from, and the current directory when it starts. The C, POSIX and C++
calls take `/` or `\`:
- a relative path, `data/level1.bin`, is from the current directory, `chdir` changing it;
- a drive, `game:/data/level1.bin`, is that drive's;
- a path from `/` goes to the kernel as written, a device path such as `\Device\Harddisk0\Partition1\...`
  (src/path.c).

xsdk names the console's other drives, in any case: `hdd:` is the hard disk's data partition, `usb:` or `usb0:` the
first USB drive, `usb1:` and `usb2:` the others, `mu:` or `mu0:` and `mu1:` the memory units, and `dvd:` the disc. A
drive with nothing in it fails with `ENOENT` (docs/HARDWARE.md, "Drives, time zones and Xbox Home, milestone 54").

`open`, `read`, `write`, `pread`, `pwrite`, `lseek`, `fsync`, `stat`, `statvfs`, `opendir`, `mkdir`, `rename`,
`unlink`, `truncate`, `ftruncate`, stdio and `std::filesystem` all work there (tests/test_files.c,
tests/test_cpp_filesystem.cpp). `statvfs`'s block is the drive's allocation unit: 16 KB on the hard disk, 32 KB on the
USB stick tried. `truncate` and `ftruncate`, and a write starting past the end, write the zeros a file grows by
themselves, as the hard disk brings back what was there before. A file opens more than once, to read and to write,
but one that's open can't be removed or renamed, so `std::filesystem::remove_all` fails on a folder holding folders
(docs/PITFALLS.md, TODO.md). Permissions can't change, and there are no links. The log, `xsdk_log_write` from any
thread, is `<title>.log` in `game:\`; `stdout` and `stderr` go there too. With a `net_log.txt` beside the `.xex` each
line also goes to a PC running `tools/net_log.py`, and with a `dbgprint.txt`, or after `xsdk_log_set_dbgprint(true)`,
to `DbgPrint` (docs/GETTING_STARTED.md, "Reading the log").

## Sockets

[tests/test_net.c](../tests/test_net.c)

BSD sockets over XAM's: TCP and UDP over IPv4, `connect`, `bind`, `listen`, `accept`, `send`, `recv`, `sendto`,
`recvfrom`, `poll`, `select`, `fcntl`'s `O_NONBLOCK`, and `getaddrinfo` for names, through XAM's DNS, with numbers for
services. The network starts at the first socket. xsdk marks each socket insecure as it makes it, as only such
sockets reach the LAN or the internet (docs/HARDWARE.md, "Sockets reach the LAN and the internet when marked
insecure"). XAM refuses `SO_ERROR`, so a failed connection says only that it failed, `EIO`. TLS 1.2 is Mbed TLS's,
ported in mbedtls-xenon.

- **Timeouts and linger:** `SO_RCVTIMEO` and `SO_SNDTIMEO` take a `struct timeval`, which xsdk gives XAM in
  milliseconds; a blocking `recv` or `send` that runs out fails with `EAGAIN`, as POSIX has it. `SO_LINGER` takes
  POSIX's `struct linger`, which xsdk turns into Winsock's two 16-bit fields. `getsockopt` reads each back as set
  (src/socket.c).
- **The link and the address,** `net.h`: `xsdk_net_link` gives XAM's link bits, `XSDK_NET_LINK_ACTIVE` with a cable
  in, and `xsdk_net_address` the console's IPv4 address, `EAGAIN` while XAM is still getting one. Both start the
  network.
- **XAM's limits** are 32 TCP sockets, 8 UDP and 16 KB buffers, which hold one download to about 0.6 MB/s at a 30 ms
  round trip. A title that wants more defines them, and xsdk reads them as the network starts, before `main` where the
  network log starts it:

  ```c
  #include "xsdk/net.h"

  const XsdkNetworkLimits xsdk_network_limits = {
      .stream_sockets = 64, .datagram_sockets = 16, .receive_kb = 63, .send_kb = 63,
  };
  ```

  XAM takes up to 232 sockets of each kind and buffers up to 63 KB, and `SO_RCVBUF` takes one socket's up to 255 KB
  (docs/HARDWARE.md, "XAM's sockets and loader, milestone 56"). In C++, include the header before the definition, so
  its `extern "C"` keeps the name the linker looks for.
- **Descriptors:** sockets are numbered from 35, up to 232 of them. `select`'s `fd_set` holds 64, so sockets numbered
  64 and up work with `poll` and the descriptor calls, not `select`; `poll` takes 64 sockets at once.
- **Loopback:** a socket can't be bound to 127.0.0.1, but one listening on 0.0.0.0 takes connections to 127.0.0.1.

## Downloading

A download cut off halfway mustn't leave a broken file where a good one was. curl_check, in curl-xenon, does it this
way, against `tools/net_http.py` on the PC:

1. Write what arrives to `<name>.part` beside the final name. FATX takes names of 42 characters at most
   (docs/HARDWARE.md, "Shaders compiled as the game asks"), so the final name has 37 at most.
2. Check the whole part against the size and SHA-256 the catalogue gave, then `fsync` it and `rename` it over the
   final name, which replaces the old file (docs/HARDWARE.md, "Files renamed on the console").
3. After a dropped connection, the part holds what arrived: ask for the rest with `Range: bytes=<its length>-` and
   append. A server that answers 200, not 206, is sending the whole file again, so start the part over.

```c
struct stat part;
const off_t have = stat("hdd:/store/game.zip.part", &part) == 0 ? part.st_size : 0;
FILE *file = fopen("hdd:/store/game.zip.part", have ? "ab" : "wb");
// ... fetch from byte `have` on, writing what arrives, then check it ...
fflush(file);
fsync(fileno(file));
fclose(file);
rename("hdd:/store/game.zip.part", "hdd:/store/game.zip");
```

A download that outlives the title, or power lost during one, isn't covered: the part keeps the old file through a
dropped connection, and FATX through a power cut hasn't been tried.

**Speed.** Raise `xsdk_network_limits`' buffers and set `SO_RCVBUF` to 255 KB on the download's socket (curl's
`CURLOPT_SOCKOPTFUNCTION`): a download onto `hdd:` went from 1.6 to 3.2 MB/s to 5.6 to 8.2, and one from the internet
from 1.1 to 5 to 8. Over HTTPS the cipher decides: ChaCha20-Poly1305 reached 8 MB/s and AES-256-GCM 1.9, the console's
CPU doing the work, so a store's server should offer ChaCha20-Poly1305 first (docs/HARDWARE.md, "Milestone 56 on the
console").

## Launching

[tests/launch_check.c](../tests/launch_check.c), [tests/launch_target.c](../tests/launch_target.c), through `xam.h`

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_launch(path, data, size_bytes)` | nothing: ends the title as `exit` does, then starts the `.xex` at `path` with `size_bytes` of `data` as its launch data | | any |
| `xsdk_launch_data(buffer, size_bytes)` | the launch data the title started with, up to `size_bytes` of it, in `buffer`; returns its size, 0 for none | | any |

- **It fails before anything ends:** `ENOENT` where there's no `.xex`, as XAM would end the title for a path to
  nothing, and `E2BIG` past `XSDK_LAUNCH_DATA_MAX_BYTES`, 1020: XAM takes more, but the launched title gets the first
  1020 bytes (docs/HARDWARE.md, "XAM's sockets and loader, milestone 56").
- **The title ends as `exit` does:** `atexit` handlers and destructors run, the display and the GPU go back to XAM, and
  the log's last line is `exit: status 0, launching <path>`; then XAM's `XamLoaderLaunchTitle` starts the next title.
- **Paths** are xsdk's: `game:`, `hdd:`, `usb:`, relative ones, or a device path such as `ExLoadedImageName`. XAM
  takes drives such as `game:` but not device paths, so xsdk gives it a `.xex` in the title's own folder as
  `game:\...`, and one elsewhere through `launch:`, a drive it links to that `.xex`'s folder with
  `ObCreateSymbolicLink` (src/launch.c); launch_check passed both on the console (docs/HARDWARE.md, "Milestone 56 on
  the console").
- **Launch data** is how a title gets its arguments; xsdk gives it no format of its own. XAM keeps it only until the
  launched title reads it, so one launched after that, or after the dashboard, finds none. xsdk reads it at the first
  `xsdk_launch_data` and keeps it.
- **Coming back:** a store passes its own path, `ExLoadedImageName`, in the data, and the title it launched launches
  that back when it's done, as launch_target does for launch_check. A title not built with xsdk goes to the dashboard
  when it exits.

## DLLs

[tests/dll_check.c](../tests/dll_check.c), [tests/dll_target.c](../tests/dll_target.c),
[tests/dll_plain.c](../tests/dll_plain.c), through `kernel.h` and `export.h`

A DLL is a `.xex` of its own that a title, or another program on the console, loads and calls by ordinal or by name.
Link it with `src/xsdk_dll.ld` at a base of its own, which `elf2xex --title-dll` reads from the ELF. A plugin, a system
DLL that stays loaded across titles, is another kind of module, built with `elf2xex --dll` ("Plugins").

```make
$(CC) -static -nostdlib -T src/xsdk_dll.ld -Wl,--defsym=xsdk_dll_base=0x8F000000 -o dll.elf dll.o $(LIBS)
python3 tools/elf2xex.py --title-dll dll.elf dll.xex
```

The base has to be free in the process that loads the DLL, which Xenia doesn't show. On a console (2.0.17559)
`XexLoadImage` answers `STATUS_CONFLICTING_ADDRESSES` at 0x8E000000 in an xsdk title, and loads at 0x8F000000. In a
Silverlight app it answers the same at 0x8A000000, 0x8C000000 and 0x8E000000, and loads at 0x8D000000 and 0x8F000000.

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `XSDK_EXPORT(ordinal, function)` | in the DLL's source, `function` exported under `ordinal`, from 1 | | |
| `XexLoadImage(path, XEX_LOAD_IMAGE_TITLE \| XEX_LOAD_IMAGE_DLL, 0, &module)` | the DLL loaded, or another reference to it if it is, and its handle in `module`; its `DllMain` called with `DLL_PROCESS_ATTACH` the first time | `XexUnloadImage` | any |
| `XexGetProcedureAddress(module, ordinal, &address)` | the address of what the DLL exports under `ordinal` | | any |
| `XexGetProcedureAddress(module, (uint32_t)(uintptr_t)"name", &address)` | the address of what the DLL exports under `name` (`elf2xex --export-name`) | | any |
| `XexUnloadImage(module)` | one reference fewer; the last calls `DllMain` with `DLL_PROCESS_DETACH` and unloads it | | any |

- **`DllMain(module, reason, reserved)` is the DLL's entry,** returning 1. The loader calls it as the DLL loads and
  unloads, and with `DLL_THREAD_ATTACH` and `DLL_THREAD_DETACH` as each thread starts and ends, the title's own among
  them; dll_check passed each of these on the console and in xenia-edge, whose loader has them
  (xenia:src/xenia/kernel/kernel_state.cc:440-470, 594-633). Nothing else runs: there's no `xsdk_start`, so a DLL that
  wants the C library's heap, files or threads sets up what they need itself, and one with C++ constructors or
  destructors fails to link (`src/xsdk_dll.ld`), as does one with `__thread` variables: the toolchain makes them
  emulated TLS, which libgcc keeps through pthread keys and the heap that `xsdk_start` sets up in a title, and a DLL
  has no TLS header either.
- **The flags repeat the image's module flags.** elf2xex makes a DLL a title module and a DLL (module flags 0x9), so
  it's loaded with `XEX_LOAD_IMAGE_TITLE | XEX_LOAD_IMAGE_DLL`. The console refused `XEX_LOAD_IMAGE_DLL` alone with
  `STATUS_ACCESS_DENIED` (0xC0000022) and loads it with both; Xenia ignores the flags.
- **Kernel and XAM imports** work as in a title: the DLL links their stubs from `libxsdk.a`, and the loader binds them
  as it loads the DLL. A DLL that imports nothing links no library and gets no import libraries header, as
  dll_plain does.
- **The base** is a multiple of 64 KB, and the whole image lies between 0x80000000 and 0x90000000, where images take
  64 KB pages, clear of the title's image (0x82000000 and up) and of every other module loaded beside it. elf2xex
  takes it from the ELF's `xsdk_dll_base`, the symbol the link defines, and refuses an image outside that range.
- **Ordinals** start at 1. One the DLL doesn't export has 0 in the export table, which Xenia gives back as the image's
  base rather than failing (xenia:src/xenia/cpu/xex_module.cc:123-138), so export ordinals without gaps.
- **Names** are for a program that looks a DLL's functions up by name. `elf2xex --export-name NAME=SYMBOL` exports the
  ELF symbol `SYMBOL` as `NAME`, and `--export-name NAME` one under its own name, through a PE export directory that
  header 0x00E10402 points to (xenia:src/xenia/cpu/xex_module.cc:158-195). A name needs no ordinal;
  XexGetProcedureAddress takes the name's address where the ordinal would go, any value above 0xFFFF. A DLL with
  names has its ordinals in that directory too, where the console's kernel then looks for them.
- **Unload a DLL before the title exits.** A run that exited with its DLL still loaded ended in System Error E71 on
  the console; the cause isn't found.
- **On the console** dll_target loads and passes dll_check with its names; built without them, its six ordinals
  resolved to the same addresses and every check that needs no name passed (docs/HARDWARE.md, "A DLL on the
  console"). dll_check as it is now, which loads the three DLLs in one run, dll_plain with no import libraries
  header among them, has run in xenia-edge only.

## Input and audio through the kernel

[samples/hello](../samples/hello/main.c), [tests/audio_check.c](../tests/audio_check.c), and SDL3's for both in
[samples/sdl3](../samples/sdl3/main.c)

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `XamInputGetState(0, 0, &state)` | controller 1's buttons, sticks and triggers in `state`; `0x48F` without one | | any |
| `XamInputSetState(0, 0, &vibration)` | the motors at those speeds | the next set; set them to 0 before ending | any |
| `XAudioRegisterRenderDriverClient(&client, &driver)` | the callback called for each frame the driver wants, about 188 a second | `XAudioUnregisterRenderDriverClient`; a call can still be running as it returns | any |
| `XAudioSubmitRenderDriverFrame(driver, frame)` | the frame queued for the driver | | the callback |

- **Controllers:** 0 to 3 are controllers 1 to 4. Sticks are signed 16 bits and read a little off centre at rest,
  triggers 0 to 255, buttons `INPUT_GAMEPAD_*` bits (docs/HARDWARE.md, "Runtime, milestone 2").
- **Audio** is fed through `audio.h` (Audio, below), which counts the frames it misses. The render driver's calls are
  here for a title that runs the callback itself, as audio_check does; the frames are as Audio says.
- **Submit a frame in every call,** a silent one when there's nothing to play, as `audio.c` does: what the driver
  plays after a call that submits none hasn't been measured.
- **Work samples out away from the callback.** No callback xsdk has run does floating point, and whether the kernel's
  audio thread may hasn't been checked; `audio.c`'s callback hands over frames its feeder filled.
- **SDL3** has both, as gamepads and audio streams, through SDL-xenon (docs/PARITY.md, "Libraries ported to xsdk").

## Audio

[samples/sound](../samples/sound/main.c), [tests/test_audio.c](../tests/test_audio.c)

`audio.h` feeds the kernel's render driver from a thread of the title's own, the feeder, which waits until the kernel
has taken a frame and then fills the next. xsdk starts no thread for it, and nothing polls.

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_audio_open(frames_ahead)` | the title's one client of the render driver, playing silence until a frame is queued; up to `frames_ahead` frames queued ahead of the one playing, 0 for 8 (43 ms), at most 16 | `xsdk_audio_close` | any |
| `xsdk_audio_next_frame(timeout_ms, &frame)` | the frame to fill once a slot is free, the same one until it's queued; the calling thread raised to +1 the first time after opening; `STATUS_IO_TIMEOUT` if no slot came free in time, `STATUS_INVALID_HANDLE` once closed | `xsdk_audio_queue_frame` | the feeder |
| `xsdk_audio_queue_frame()` | the frame queued, after those queued before it | | the feeder |
| `xsdk_audio_stats(&stats)` | nothing: the counts since opening | | any |
| `xsdk_audio_close()` | the client unregistered, and a feeder waiting in `xsdk_audio_next_frame` returned | `xsdk_audio_open` | any |
| `xsdk_audio_speakers(&speakers)` | nothing: the dashboard's audio output, stereo or 5.1 | | any |

- **A frame** is 256 samples of each of 6 channels at 48 kHz, floats in the CPU's own byte order, big-endian, a
  channel after another: `XSDK_AUDIO_FRONT_LEFT`, front right, centre, low frequency, back left, back right
  (docs/HARDWARE.md, "Runtime, milestone 2"). Write all six each time, silence included, as slots are reused. The
  frames are cached memory, where plain stores play as written, with no flush (docs/HARDWARE.md, "Runtime, milestone
  2").
- **What happens each 5.33 ms:** the kernel calls xsdk back on a thread of its own, on hardware thread 4. xsdk hands
  it the oldest queued frame, or silence if none is queued, and wakes the feeder by `KeSetEvent` on its event's
  object, the only way that thread can (docs/HARDWARE.md, "Audio's feeding, milestone 58").
- **The feeder's priority:** its first `xsdk_audio_next_frame` after opening raises it to +1, unless the title set it
  higher. At +1, beside a busy thread on its hardware thread, a feeder woke within 3 us of each frame the kernel took,
  and the busy thread lost nothing measurable; at the default it waited up to 20 ms, as two threads at one priority
  take turns of 20 ms (docs/HARDWARE.md, "Audio's feeding, milestone 58"). Its fills run ahead of the default threads
  on its hardware thread, so keep them short, or give the feeder a hardware thread of its own; a title can lower it
  after that first call.
- **The stats,** from `xsdk_audio_open`:
  - `played`: frames the kernel took from the queue, about 188 a second.
  - `silent`: frames the kernel got as silence because none was queued, from the first frame queued on. Each is a gap
    you'd hear; log them, and a title's log shows underruns with nobody listening.
  - `fewest_queued`: the fewest frames queued as the kernel came for one, how close the feeder came to an underrun;
    0 once one happened.
  - `longest_wait_us`: the longest a slot the kernel freed waited for the feeder's next frame, its lateness and its
    fill together. A feeder that stops on purpose counts here too.
- **Frames ahead:** 8, 43 ms, by default, as stability comes before latency. The queue must hold the longest the
  feeder can be held up: Dusklight's renders took up to 27.7 ms and its waits for its own audio lock up to 7.8 ms
  (docs/HARDWARE.md, "Audio's feeding, milestone 58"). Ask for fewer to cut latency.
- **Closing** wakes a feeder waiting in `xsdk_audio_next_frame`, which returns `STATUS_INVALID_HANDLE`. The frames
  and the event stay allocated to the end, as a callback can still run after unregistering returns, and the next
  `xsdk_audio_open` reuses them. One client a title: close before opening again.
- **The speakers:** `XAudioGetSpeakerConfig` gave the word `0x00010001` on the console with the dashboard at Dolby
  Digital 5.1, as Xenia always does (xenia:src/xenia/kernel/xboxkrnl/xboxkrnl_audio.cc:22-26), and `0x00000001` at
  stereo, so `xsdk_audio_speakers` says 5.1 when the word's high half is set. The driver takes 6 channels either way,
  and on a stereo set the centre and back channels sound as a downmix allows (docs/HARDWARE.md, "Runtime, milestone 2").
  A title that offers a stereo and a surround mix picks its default from it.
- **SDL3** feeds through it: SDL-xenon's device thread is the feeder, and its default device reports this format,
  so SDL, and FAudio's mastering voice by default, mix at 48 kHz in 5.1 without converting (SDL-xenon's
  docs/README-xsdk.md).

## Saves, the user and XAM's dialogs

[tests/save_check.c](../tests/save_check.c), [tests/test_xam.c](../tests/test_xam.c), through `xam.h`

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `xsdk_xam_prepare(&overlapped)` | the overlapped zeroed, with an event of its own | `xsdk_xam_returned` if the call didn't pend, else `xsdk_xam_wait` once it's done | any |
| `xsdk_xam_returned(&overlapped, XamCall(..., &overlapped))` | `ERROR_IO_PENDING` while XAM runs the call, else its result | | any |
| `xsdk_xam_wait(&overlapped, timeout_ms, &length)` | `ERROR_IO_INCOMPLETE` until the call is done, then XAM's result and length | | any |
| `xsdk_save_mount(&save, user_index, "save", file_name, display_name)` | the package opened, or made, as `save:` once `xsdk_save_wait` says it's done | `xsdk_save_unmount` | any |
| `xsdk_save_unmount(&save)` | the package flushed then closed, once `xsdk_save_wait` says it's done; files still open in it fail | | any |
| `xsdk_xam_signed_in_user(&user_index, gamertag)` | the first signed-in user and their gamertag; `ERROR_NO_SUCH_USER` with nobody | | any |
| `xsdk_xam_keyboard(...)`, `xsdk_xam_message_box(...)` | the dialog open; its text or button lands once the call is done | | any, while the drawing thread presents |
| `xsdk_system_ui_open()` | whether the Guide or a dialog of XAM's is up | | one thread, once a frame |

- **Poll once a frame, with a timeout of 0.** The Guide and XAM's dialogs show only while the title keeps presenting
  (docs/HARDWARE.md, "The Guide shows through VdSwap"), so a wait that blocks the drawing thread on a dialog never
  ends. A timeout is for a thread that doesn't present.
- **Keep the overlapped and the `XsdkSave` alive** until the call is done: XAM writes into them as it finishes.
- **Saves with nobody signed in** belong to `XSDK_XAM_USER_NONE`; user 0's fail then
  (results/2026-10-19-milestone-51/probe_xam.log). Delete an unmounted one with
  `XamContentDelete(save.user_index, &save.data, &save.overlapped)`, prepared and waited for as above.
- **A title ID keeps saves apart:** packages sit in `Content\0000000000000000\<title ID>\00000001\` on the hard disk,
  a folder for each title ID, and every title without one of its own shares 0x5853444B's. Give it one, and the name
  the dashboard shows, with `xsdk_add_xex(target TITLE_ID 0x... NAME "...")`.
- **Pause for the Guide** while `xsdk_system_ui_open` says it's up; a dialog's own call says when it closes.

## The console's settings

[tests/test_system.c](../tests/test_system.c), through `system.h`

At start-up xsdk sets newlib's time zone, `TZ`, from XAM's `GetTimeZoneInformation`, so `localtime`, `mktime` and
`strftime`'s `%Z` give the console's local time, daylight saving included; a title's own `setenv("TZ", ...)` and
`tzset()` replace it. `xsdk_system_language()` is the console's language, `XGetLanguage`'s number, which
`XsdkLanguage` names, and `xsdk_system_country()` its country, XAM's number for it in its list of locales, 36 for the
US. A console set to US Eastern gives `TZ` as `<EST>5:00<EDT>4:00,M3.2.0/2:00:00,M11.1.0/2:00:00`; one with no time
zone set gives UTC (docs/HARDWARE.md, "Drives, time zones and Xbox Home, milestone 54").

## Plugins

Through `plugin.h`; unverified until milestone 69 step 4 runs on the console (docs/scope/69-usb-ethernet.md)

A plugin is a system DLL, which the kernel keeps loaded across titles, as DashLaunch loads its plugins from
`launch.ini`. `xsdk_add_plugin(target BASE address)` (cmake/xsdk.cmake) links an `OBJECT` library of C into
`<target>.xex`.

| Call | Leaves set | Undone by | Threads |
|---|---|---|---|
| `plugin_main(module)`, the plugin's own | its code running on a system thread of its own, on hardware thread 2, once the kernel has loaded it; `module` is its handle | returning, which unloads the plugin and ends the thread | its own |
| `xsdk_plugin_log_open(path)` | `xsdk_plugin_log`'s lines going to the end of the file at `path`, a device path in a folder that exists | | any |
| `xsdk_plugin_log(format, ...)` | one more line, formatted by the kernel's `_vsnprintf`; the file is opened for each, so lines keep coming as titles change | | the plugin's |

- **What a plugin links** is `libxsdk_plugin.a` alone: its entry, its log and the kernel's imports (`kernel.h`). The
  rest of libxsdk and newlib, `malloc` and stdio among them, assume a title, so a call into them fails the link.
- **No floating point or VMX:** the kernel may run a plugin's code in a DPC, which saves neither
  (xcn:docs/INTERNALS.md:122-124). Plugins build with `-msoft-float -mno-altivec`, so floating point fails the link,
  and `tools/check_plugin.py` fails a plugin whose code holds either kind of instruction. xsdk's GCC keeps r14-r31
  whole (tools/toolchain/gcc-xsdk.patch:741), so the kernel calls a plugin's functions directly, with no thunks.
- **The base:** a plugin loads only at its own, on 4 KB pages in 0x90000000-0x9FFFFFFF, clear of every other module.
  On kernel 17559, 0x91429000-0x91680000, between `hud.xex` and `ximecore.xex`, holds no system module
  (xcn:xbox360/build.sh:37-40).
- **Loading one from a title:** `XexLoadImage(path, 8, 0, &module)`, ordinal 0x199 found with
  `XexGetProcedureAddress`, with the thread's process type, byte 0x73 of its thread object, 2 for the call
  (xcn:xbox360/loader.c:6-12).

## Porting: the C and POSIX calls

A C17 or C++23 program builds with newlib, libstdc++ and xsdk's POSIX layer. What links, by a link of every name below
against `libxsdk.a`, newlib and libstdc++ on 2026-10-19, and milestone 70's calls by xsdk_test's link on 2026-10-30
and 2026-10-31:

- **Has:** stdio, strings, math, `malloc`, `aligned_alloc` and `posix_memalign`, `fnmatch`, `time`, `clock`,
  `strftime` and the rest of `time.h`, in the console's time zone, `setjmp`, `getenv` and `setenv`; `open`, `openat`,
  `close`, `read`, `pread`, `write`, `pwrite`, `lseek`, `fstat`, `fsync`, `fdatasync`, `sync`, `ftruncate`,
  `fstatvfs`, `isatty`, `stat`, `statvfs`, `access`, `chmod`, `fchmod` and `fchmodat` (the owner's write bit, as the
  read-only attribute), `chdir`, `getcwd`, `realpath`, `mkdir`, `rmdir`, `unlink`, `unlinkat`, `rename`, `truncate`,
  `utime`, `utimes`, `readlink`, `pathconf`, `basename`, `dirname`, `opendir`, `fdopendir`, `readdir`, `rewinddir`,
  `closedir`; `pthread_create`, `join`, `detach`, `pthread_exit`, attributes and stack sizes, read back too, mutexes,
  condition variables on `CLOCK_REALTIME` or `CLOCK_MONOTONIC`, read-write locks, `once` and keys, scheduling
  priorities, `sched_yield`; unnamed `sem_*`; anonymous `mmap`, `munmap`, `mprotect`, `msync`, `mlock`, `munlock`;
  `clock_gettime`, `clock_getres`, `gettimeofday`, `nanosleep`, `sleep`; `sysconf`, `getpagesize`, `getentropy`,
  `uname`, `getpid`, `kill`, `raise`, `signal`, `abort`, `exit`, `atexit`; the sockets above, `getaddrinfo`,
  `getifaddrs`, `inet_pton` and `inet_ntop`; C++23's threads, atomics, exceptions, `chrono`, `filesystem` and `format` (docs/PARITY.md).
- **Refuses at run time:** file-backed/shared/fixed mappings and `PROT_EXEC`, `ENOTSUP`; `pthread_cancel`, `link` and
  `symlink`, `ENOSYS`; `fcntl` on a file, `ENOSYS`; `chmod` without the owner's write bit on FATX, which keeps no
  read-only attribute, `EPERM`.
- **Doesn't link:** processes, `fork`, `vfork`, `execve`, `wait`, `waitpid`;
  `dlopen`; `dup`, `dup2`, `pipe`, `socketpair`; `readv`, `writev`, `lstat`, `fstatat`, `faccessat`,
  `chown`, `fchown`, `umask`, `utimensat`, `futimens`, `mkdirat`, `renameat`, `fpathconf`; `usleep`
  (`nanosleep` is there); `clock_nanosleep`, `times`, `alarm`; `sigaction`; named semaphores (`sem_open`);
  `pthread_kill`, `pthread_sigmask`, `pthread_atfork`, barriers and spin locks; C11's `thrd_create`;
  `sched_setaffinity` (`xsdk_thread_move` is there); `getuid`, `geteuid`, `getppid`; `gethostbyname` and
  `getnameinfo` (`getaddrinfo` is there); `getrandom` (`getentropy` is there); `ioctl`.

A port supplies what it needs of the last list itself, on the calls above, or leaves it out; one that supplied a call
xsdk has since gained drops its own, or the link finds the name twice. Shared libraries don't exist: everything links
into the one `.xex` (cmake/xsdk.cmake builds static libraries).
