# Before and after

Each title here but the last shows one fix to the shader compiler, or to how the SDK hands shaders to the GPU.
`build.sh` builds it twice, against the SDK as it was before the fixes (commit 6fc9217) and against this checkout:

```
make
sh samples/accuracy/build.sh
```

The titles land in `build/accuracy`, as `<demo>_before.xex` and `<demo>_after.xex`. **Before has a red bar along the
top, after a green one.** Press Back to end one.

In the shader demos the left half is drawn with what was fixed and the right half with the same sum written another
way, which both compilers get right. So before, the halves differ; after, they match.

| Demo | What to look at | Before | After |
| --- | --- | --- | --- |
| `pow` | A lit ball, its light going round | The left ball is only red | Orange, with a white shine and a blue rim |
| `length` | Rings spreading from a point | The left half is black or broken | Coloured rings |
| `reflect` | A round mirror in a lens | The left half is noise in four flat quarters | Smooth coloured rays |
| `select` | Three balls passing in front of each other | No balls on the left | Darker the farther away |
| `branch` | A ball over a floor | No ball on the left | A yellow ball |
| `second` | Hills under a sky | Only sky on the left | Green hills |
| `channel` | A plasma with a red glow | No red on the left | A red glow in the middle |
| `integer` | Four bouncing bars, two of them pale | The left half's pale bars are the wrong colour | Pale blue |
| `vectors` | Lava, black to white by its height | The left half is all grey | Bands of black, red, yellow and white |
| `locals` | Three ribbons weaving over a sky | The left half is all grey | Red, green and yellow over blue |
| `cutout` | A turning star | The left star sits in a solid red square | Two stars, each cut out |
| `stages` | Waves between two colours | The left half is grey | The same colours in both halves |
| `parts` | A turning spiral | The left half is empty: the compiler refused its shader | A spiral in each half |
| `points` | A row of bouncing points, their sizes pulsing | The left points are dots 1 pixel wide | Large squares |
| `divide` | Tiles of 3 by 3 cells sliding through zero | Left and low on the left half, tiles start a cell late and too bright | Even tiles |
| `tan` | A net of curved lines | Only level lines on the left | Lines both ways |
| `atan` | A turning pinwheel | Noise near the top and bottom of the left wheel | Clean blades |
| `round` | Bars climbing in half steps | The left bars pair up differently | As the right |
| `rejected` | A turning triangle in each half | Every other second the left one's colours go wrong | They match throughout |
| `flat` | A turning ball of flat faces in each half | The left ball's faces are smears of several colours | Each face one colour, as the right |
| `stale_vertex` | Two turning triangles in each half | The left half's lower one is missing | Two in each |
| `stale_recorded` | The same, the left ones from a recording | The left half's lower one is missing | Two in each |
| `stale_pixel` | Three squares down each half, trading colours | The left three are all one colour | Red, green and blue |

The last three show the GPU keeping a shader's old code, and need the console: Xenia reads the code at every load. Each
sets its vertex buffer once for the draws it compares, as setting it again between them makes the GPU load the code
again, hiding the fault (results/2027-01-01-gpu-accuracy/README.md).

`flat` needs the console too: Xenia blends a flat input (xenia:src/xenia/gpu/registers.h:247, which it doesn't read), so
there after looks like before. Two consoles draw it right (results/2027-01-01-flat-inputs/README.md).

Each title writes a log, `<demo>_<before or after>.log`, with its check at frames 30, 100 and 170: how much of the
picture differs between the halves.

## Blending by two colours

`two_colours.xex` is one title, as the GPU can't do what it asks for. In OpenGL and Vulkan a pixel shader can give a
second colour, `layout(location = 0, index = 1)`, that isn't drawn but says how much of what's behind comes through, in
red, green and blue apart. The title asks whether this GPU can do that, with glass over moving stripes:

- **Top left**, the glass as it should look, made with the blender's constant colour, which does for one that's the same
  all over.
- **Top right**, what the compiler says of a shader that gives a second colour. Before, it drew one that gives no first
  colour as if it were the first, without a word, and refused one with both as having "two colour outputs at location
  0".
- **Below**, the glass by each of the 32 codes the GPU's blend register has room for. A tile's top is the bare stripes
  and its bottom the glass over them. Xenia names 15 of the codes, none of them a second colour's
  (xenia:src/xenia/gpu/xenos.h:708-723); the other 17, 2, 3 and 17 to 31, come in one at a time over the first two
  seconds.

Three seconds in, the title reads the tiles back, renames each by what its pixels show, and says in green which codes
read the second colour. `SECOND` on a tile would mean that one does, and it would look like the top left. The log gives
the share of red, green and blue each code lets through.

On a Y1 and an Oban GPU none does, and none of the 17 stops the GPU, but the two consoles don't look alike: 18 to 31 are
all `one` on the Y1, and a mix of other factors on the Oban (docs/HARDWARE.md, "Flat inputs, and the blend codes without
a name"). On another GPU, the log names each code before it's drawn, so if one freezes the console its last lines say
which.
