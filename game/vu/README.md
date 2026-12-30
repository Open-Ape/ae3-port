# The vector programs (`game/vu`)

The PlayStation 2 has two vector units with small programs of their own. The game loads four of them. Here they are as C++
functions that work on the same data as the originals. The American, the European and the Japanese version load the same programs into VU1; the recorded runs
below come from the American one.

| File | Unit | What it does |
|---|---|---|
| `vu0.cpp` | VU0 | Skinning, matrix products, "is this box in the picture"; called by the game's own code |
| `vu1_model.cpp` | VU1 | The main renderer: everything made of models, also shadows and single pictures |
| `vu1_particles.cpp` | VU1 | Rain, snow, dust |
| `vu1_movie.cpp` | VU1 | Movie pictures to RGB |
| `vu.h` | | The interface of all four |
| `jacket.h` | | An option of the port, see [Kei's jacket](#keis-jacket). Not a part of the original programs |
| `vu_math.h` | | The arithmetic. The only place that decides how it is done |
| `vu1_common.h`, `vu_common.cpp` | | Access to the data memory, sending packets, the error message |
| `tests/` | | See the end of this page |

To draw models with a graphics card, read "Words and buffers", "The data memory", "How a model arrives" and "The commands". The
last section of those, "Drawing it yourself", says which parts are not needed then.

Contents: [Words and buffers](#words-and-buffers) - [The data memory](#the-data-memory) - [How a model arrives](#how-a-model-arrives) -
[The commands](#the-commands) - [Calculations](#calculations) - [Packets](#packets) - [Drawing it yourself](#drawing-it-yourself) -
[Particles](#particles) - [Movie](#movie) - [VU0](#vu0) - [Kei's jacket](#keis-jacket) - [Arithmetic](#arithmetic) - [Tests](#tests)

## Words and buffers

- A **word** here is 128 bits: four lanes x y z w, each a float or an integer of 32 bits. The unit reads integers as the lower 16
  bits of a lane. An address counts words. VU1 has 1,024 of them; addresses wrap around.
- The VIF (the unit's input port) unpacks data to fixed addresses, or to a buffer that starts at **`top`**, and then starts the
  program. In all recorded runs of the main renderer `top` is 229, except for a few at the very start with 0. All addresses below
  that say "top + n" are in this buffer.
- Matrices are four words, one per column: `result = x * M0 + y * M1 + z * M2 + w * M3`. World to screen and so on are always
  multiplied from the left in this sense.
- "Integer" lanes that hold flags use bit 15 (`0x8000`). The game writes them as `0x8000` or `0xFFFF8000`; only the lower 16 bits
  count.

## The data memory

This is the memory of the main renderer. Everything from 458 on stays between starts of the program until something overwrites it.

| Address | Words | What |
|---|---|---|
| 0 / 148, 377 | | Packets under construction: the two addresses in word 1023 |
| top + 0 ... | | Command list, and the batch's indices, texture coordinates and colors, see below |
| 458 | up to 18 | End of the command list for every batch of the current material. The list of a batch jumps here |
| 476 | 80 | **Positions** x y z, w = 1, in the space of the part |
| 556 | 80 | **Normals** x y z |
| 636 | 80 | Positions after the camera ("clip space"). In the picture if x, y and z are between -w and w. Written by command 21 |
| 716 | 80 | **Light** r g b a: the sum of all light commands. Command 21 sets it to 0 |
| 796 | 80 | Calculated texture coordinates s t q (commands 800 to 923) |
| 876 | 42 | Packet for the rest of one clipped triangle |
| 918, 948 | 30 each | The clipper's corners: position, color, texture coordinates |
| 978 | 4 | Matrix: part to world |
| 982 | 4 | Matrix: world to part |
| 986 | 3 | Matrix for normals, part to world |
| 989 | 3 | Matrix for directions, world to part. Its w lanes hold leftovers |
| 994 | 4 | Matrix: world to screen (before the division by w) |
| 998 | 4 | Matrix: world to clip space |
| 1002 | 1 | Clip space to screen: factor of x y z |
| 1003 | 1 | Clip space to screen: offset of x y z |
| 1006 | 4 | Shared by three commands: matrix for texture coordinates (800, 801), sides of a sprite (1810), depth constants (1580) |
| 1010 | 1 | A sphere around the part: middle x y z, radius w, in the space of the part |
| 1011 | 1 | The part: x = first vertex (0 in the game's data), **y bit 15 = triangles have to be clipped**, **w = number of vertices** |
| 1012 | 1 | GIF tag of clipped triangles: y = kind of drawing, z = registers. Bit 0 of y = every triangle has one color |
| 1013 | 1 | Color factor r g b a. 128 stands for 1.0 on the graphics chip; the game writes 128 there |
| 1014 | 1 | Ambient light r g b a. (1 1 1 1) for a material without light, (0 0 0 1) or the scene's color for one with light |
| 1015 | 1 | Curve of the highlights: `x c.x + x^2 c.y + x^4 c.z + x^8 c.w` |
| 1016 | 1 | Fog: z = constant, w = factor of 1 / w |
| 1017 | 1 | Direction to the eye, for highlights |
| 1018 | 1 | The batch: offsets from top of the texture coordinates (x), colors (y) and indices (z); **w = number of indices** |
| 1020 | 3 | Numbers that the clipper parks. Nothing else reads them |
| 1023 | 1 | z = address of the next packet, w = the one after it. x is `0x8000`: the word is an empty packet |

## How a model arrives

A model consists of **parts** of at most 80 vertices. Every part is drawn with one or more **materials** (surfaces), and each
material's triangles come as **batches** of at most 20 indices. The VIF starts the program after each step, always at 0x0008. These are the
steps in the order in which they come, with the command list that each one brings. The lists are the ones that occur in 5,874 recorded
starts; the number says how often.

1. **Camera** (143): `17` with the scissor rectangle for the graphics chip, `400` to 1016 (fog) and 1017 (eye), or only 1017, then
   `400` to 994..1003 (both matrices, factor and offset), `10`.
2. **Material state**: `17` with the registers of the graphics chip (386: only that; texture, blending, alpha test), and mostly
   `400` to 1012..1014 (tag, color factor, ambient; 383). With highlights it goes up to 1015. `350` can follow, to clear the light
   for a second pass. `10`.
3. **Material commands** go to 458 without a start of the program: in this order `360` or `1680` if the material hides back faces
   or is a shadow, `182` if a color animation runs, `905` with a matrix if the texture moves, then `988` or `990` with the
   tag's second word. They end with 0.
4. **Object** (172): matrices to 978..991. The recordings show `400` to 1012..1014 and 978..981 (for shapes that code makes), or an
   upload without a command.
5. **Part**: positions to 476 and normals to 556, then `400` to 1010..1011 (392) or 1011 (163) and `21`. Now the vertices are in
   clip space and their light is 0.
6. **Lights** (168 with `700`): any of the light commands, several in one list, for the vertices of this part.
7. **Calculated texture coordinates** (5 with `800`), for materials that mirror their surroundings.
8. **Batches** (4,062): indices, colors and texture coordinates to the buffer, `400` to 1018, then `14` to 458, where the rest of the
   material's list runs and draws. Shapes that code makes bring the drawing command themselves (156).

### A batch in detail

With the offsets the game uses (word 1018 = 43, 23, 3 as **integers in x, y, z: texture coordinates at top + 43, colors at top + 23,
indices at top + 3**):

| Address | What |
|---|---|
| top + 0 | `400`, y = 1019, z = 1018: the next word goes to 1018 |
| top + 1 | 43, 23, 3, number of indices |
| top + 2 | `14`, y = 458 |
| top + 3 + i | **Index** i. x bits 0-14: vertex of the part. **x bit 15: do not draw the triangle that ends here.** y bit 15: this triangle runs the other way round. z w repeat x y |
| top + 23 + i | **Color** i: r g b a as floats, 1.0 = as in the texture |
| top + 43 + i | **Texture coordinates** i: s t q as floats, q = 1 |

The indices of a batch are **one triangle strip**: corner i makes a triangle with i - 1 and i - 2. The first two corners always have bit
15, and others where a new strip begins. In a strip every second triangle runs the other way round; the game stores that
explicitly in y, so the direction of a triangle does not depend on its place in the batch. Colors and texture coordinates belong to the
corner, position, normal and light to the vertex.

The y of the drawing command and of word 1012 is the upper half of the tag's first 64 bits, so bits 15 to 25 are the graphics chip's PRIM
register:

| Bits of y | Meaning | In the recordings |
|---|---|---|
| 15-17 | 4 = triangle strip, 5 = fan | drawing command: 4; word 1012: 5, for clipped triangles |
| 18 | 1 = colors blend between corners | 1 |
| 19 | texture on | 1, sometimes 0 |
| 20 | fog on | both |
| 21 | alpha blending on | 1 |
| 28-31 | values per corner | 4 |

Values seen for the drawing command: `0x402E4000` (texture), `0x403E4000` (texture, fog), `0x40264000` (no texture).

## The commands

A command is a word: x = its number, y and z = numbers for it. Its **parameters** are the words behind it. The number is the address of the
routine in the original program divided by 8; that is why they look arbitrary. "Rec." says how many of the recorded starts use it.
All others were compared with the interpreter only, with inputs that were made for it.

| Number | Parameters (words) | Rec. | What it does |
|---|---|---|---|
| 0 | | 5,874 | End |
| 10 | | 912 | Wait until the last packet has gone out (sends the empty packet in 1023) |
| 14 | y = address | 3,881 | Go on with the list there |
| 17 | y words | 912 | Send these words to the graphics chip as they are |
| 21 | | 555 | Transform all vertices of the part: 636 = clip * object * position; light = 0 |
| 57 | 7 | 0 | Up to four parallel lights |
| 102 | 7 | 0 | Highlights of up to four parallel lights |
| 182 | 2 | 0 | Batch: color = color * first + second |
| 200 | 2 | 0 | Light at a point |
| 264 | 2 | 0 | Its highlight |
| 350 | | 2 | Light = 0. Clears one vertex more than there are |
| 360 | y = 1.0 or -1.0 | 232 | Batch: hide triangles that show their back (or front) by setting bit 15 of their index |
| 400 | y - z words | 6,220 | Copy them to the addresses z to y - 1 |
| 410 | 4 | 0 | Light with a cone |
| 530 | 4 | 0 | Its highlight |
| 700 | 3 | 168 | Light from sky and ground |
| 740 | 3 | 0 | Light by distance |
| 800 | y = address of a matrix | 5 | Texture coordinates = matrix * (normal in the world) |
| 801 | y = address of a matrix | 0 | Texture coordinates = matrix * (position in the world) |
| 845 | 2 | 0 | Texture coordinates from the angles to a light |
| 905 | 4 | 709 | Batch: texture coordinates = matrix * (s t q 1) |
| 920 | y = address of a matrix | 0 | Like 800, combined with the coordinates that are there |
| 923 | y = address of a matrix | 0 | Like 801, combined with the coordinates that are there |
| 970 | 0, see below | 0 | Move every vertex along its normal |
| 988 | 1 | 4,054 | Draw the batch with its own texture coordinates |
| 990 | 1 | 8 | Draw the batch with the calculated texture coordinates |
| 1580 | | 25 | Pull the part towards the camera |
| 1620 | 1 | 0 | Shadow volume: move vertices away from a light |
| 1680 | | 0 | Shadow volume: colors that count front and back |
| 1810 | 2 | 0 | One picture that faces the camera |
| 1920 | 5 | 0 | One picture with four given corners |

Any other number stops the program with a message. The start address 0x0040 (`single`) runs only the command at top and ends; the game uses
it with 10 and 1810.

## Calculations

All light commands work in the space of the part: they turn the light with 982..985 or 989..991 instead of turning every normal. They
add to 716. `n` is the normal, `p` the position, `[a]` means not less than 0. Vectors are multiplied as dot products.

- **57**: words 0-2 are the directions to the lights, sorted by lane: word 0 has the x of all four, word 1 the y, word 2 the z. Words 3-6 are
  their colors. A light that is not there has zeros. `light += sum of color * [n . direction]`. The directions are in the world.
- **102**: the same with the curve of 1015: `light += sum of color * [curve(n . h)]`. The game puts the middle between the direction to the light and
  the direction to the eye (length 1) in the place of the direction.
- **200**: words: place in the world, color. `d = place - p`; `light += color * [d . n] / |d|^2`. The direction is not divided by its length, so the
  light becomes weaker with 1 / distance.
- **264**: the same words. `h` = word 1017 (direction to the eye) plus `d / |d|`, made length 1; `light += color * [curve(n . h)] / |d|`.
- **410**: words: place, color, direction, then x = cosine of the edge, y = sharpness, z = squared cosine for the test of the whole part, w = factor of
  the part's radius. First it tests whether the sphere in 1010 touches the cone at all; if not, nothing happens. Then
  `light += color / |d| * clamp((direction . -d / |d|  - x) * y) * clamp(n . d / |d|)`, clamped to 0 .. 1.
- **530**: the same words; highlight with `curve((n . h) * inside)`, divided by the distance.
- **700**: words: direction up, color of the sky, color of the ground. `f = n . up`; `light += sky * (0.5 + 0.5 f) + ground * (0.5 - 0.5 f)`.
- **740**: words: place, color, curve. `light += color * min([|d|^2 c.x + |d| c.y + c.z], c.w)`. The normal does not matter.
- **800, 801**: matrix times 986..988 (normal) or 978..981 (position). Only s t q are written. With 800, the game sends the matrix with 400 to 1006
  first and then the command with y = 1006.
- **920, 923**: `(s t q) = (s q' + s' q, t q' + t' q, q' q)`: the sum of both coordinates as fractions. The second matrix gives s' t' q'.
- **845**: words: place, direction. `s = 0.5 + 0.5 (direction . n)`, `t = 0.5 + 0.5 (d / |d| . n)`, q = 1.
- **970**: `position += n * distance`, x y z on their own. The distances are not parameters: they are the lanes **y z w of the next command's word**,
  which runs as a command afterwards. It moves one vertex more than there are.
- **1580**: finds the smallest `w - 1` of the part; `shift = min(max(-smallest, 1008.x), 0)` is negative. The position in clip space is multiplied by
  `(w0 + shift) / w0` with w0 of the first vertex, and z becomes `w * 1006.z + 1007.z`. The picture stays the same, only the depth changes. For
  pictures on walls and floors.
- **1620**: word: light in the world, w = how far. Vertices whose normal points away from the light move by 8 w along the ray **towards** it, so w has to be negative. A vertex at
  exactly 90 degrees moves by 0.5 w (8.5 w if the result is negative zero).
- **1680**: r and b = 0, a = 128, g = 1 if the triangle that ends here shows its front and 255 for its back. With blending that adds, the frame buffer
  counts how many volumes a point is in. Places are rounded to the graphics chip's 1/16 points before the direction is decided. If bit 15 of
  1011.y is clear, the points at 636 go through both 978 and 994; if it is set, only through 1002 and 1003.
- **360**: triangle a b c shows its back if `a . (b x c)` of x y w in clip space, times y of the command, is negative, turned round if y bit 15 of the
  index is set.
- **1810**: words: color (0 .. 1, multiplied with 1013), place in the world. 1006 and 1007 are the sides in the world, 1009 the part of the texture s0 t0
  s1 t1. The four corners are place +- half a side. Nothing is drawn if it is behind the camera or if a corner is outside of 0 .. 4094 on the
  screen or has a negative depth. Tag from 1012.
- **1920**: words: color (0 .. 255), then four places in the world. The whole texture. The first and second corner have s = 0, the first and the last t = 0.

**Drawing** (988, 990). For corner i with vertex v:

    screen   = clip[v] * (1002) + clip[v].w * (1003)          place = screen.xyz / screen.w
    color    = batch color[i] * (light[v] + ambient) * color factor        limited to 0 .. 255
    fog      = 1016.z + 1016.w / screen.w                     limited to 0 .. 255; 255 = no fog
    s, t, q  = texture coordinates / screen.w

The factor and offset stand for a drawing area of 4,096 x 4,096 points whose middle is about 2,047.5; the game sets the visible window with the
offset register of the graphics chip. "Clip space" is wider than the visible picture, because the chip itself cuts at the window's edge: it
only has to be small enough that no place leaves the 4,096 points. z grows towards the camera, up to 24 bits.

If bit 15 of 1011.y is set, triangles are tested first. Triangles that are completely inside stay in the strip. A triangle with all corners beyond one side is left out. Every
other one is left out of the strip, cut at all six sides (near, far, left, right, top, bottom) and sent as a fan in a packet of its own **before** the strip.
Corners on a cut get 0.001 added to their color. Without the bit nothing is tested: the game has found before that the part is completely
inside.

## Packets

Every packet starts with a GIF tag: x = number of corners and bit 15 (end of packet), y as above, z = the registers `0x512A`. So each corner has four words: fog (in w, 12.4
fixed point), texture coordinates s t q, color as integers, place: x y as 12.4 fixed point, z with 4 more bits, w. In w, bit 15 means "do not draw the triangle that ends here".
The lower bits of the place's w have no meaning for the graphics chip: without clipping it is the index from the batch, with clipping the fog.

`Output::packet` gets every packet in the order of the original, with all words. Packets are rewritten in place, so copy what has to stay.

## Drawing it yourself

- Take the parts (positions, normals), batches (indices, colors, texture coordinates) and constants when the VIF unpacks them; run the list's commands on
  them as above.
- A batch is an indexed strip with cuts. Draw triangle (i - 2, i - 1, i) for every i >= 2 whose index does not have bit 15. For the direction use y bit 15, not
  the parity.
- Position: `world to clip * part to world * position` can go to a graphics card directly. It uses -w .. w for all three axes; if the card wants z from 0 to
  w, use `(z + w) / 2`. The clip space is wider than the visible window: scale x and y so that `clip * 1002 + 1003` hits the window. With
  1002 = (sx, sy, sz) and the window's middle and half size (mx, my, hx, hy) in the 4,096-point area: `x' = (x sx + w (1003.x - mx)) / hx`, the same for y (whose
  direction is down on the screen).
- Leave out: clipping, 10, 1020..1023, the two packet addresses, the 80 and 20 limits.
- Keep: fog from 1 / w as above, colors where 128 = 1.0 (up to 255, so about 2.0) and the limit at 255 **before** they are interpolated.
- 17 carries registers of the graphics chip (textures, blending, tests, scissor). It has to be understood by the part that emulates the chip.
- 360 can become the card's own back face test if y bit 15 of all indices is used to turn the triangles.

## Particles

Three programs for one kind of input. They make `count` places in a box, at random but the same every time, and move them.

| Address | What |
|---|---|
| top + 0 | Matrix world to clip space (4) |
| top + 4 | Matrix clip space to screen (4) |
| top + 8, 9 | The box: corner, size, x y z |
| top + 10 | How far everything has moved, as a fraction of the box. What leaves on one side comes back on the other |
| top + 11 | x: number of particles |
| top + 12 | Start of the random numbers, one for each axis: floats from 1 to 2 |
| top + 13, 14 | Texture coordinates of both ends s t q |
| top + 15 | Half the size of a picture in clip space (x y); for the long lines the way from one end to the other in the world |
| top + 16 | Color r g b a, integers. For the long lines: the GIF tag |
| top + 17 | GIF tag |

Random numbers: 23 bits; each step shifts left by one and puts bit 4 xor bit 22 in at the bottom (`ee_vrstep`).

- **0x0000 Lines** and **0x0A20 Flakes** draw two opposite corners of a rectangle with one depth. Alpha grows with the distance: `w / 100`, up to 1. Flakes
  also fade near the walls of the box: 6 times the distance as a fraction.
- **0x04A0 LongLines** draws a line between two places with their own depth.
- What is outside of the picture gets bit 15 in w of its place instead of being left out.
- The loops of the original work on several particles at once, so there are always at least 3, 2 or 4 (Lines, Flakes, LongLines).

Each particle is a packet of its own, written to 512 and 768 in turn.

## Movie

A start at 0x0000 reads the constants, one at 0x0048 (all rows) or 0x0848 (rows of one field) turns one block of 16 x 16 points into RGB.

| Address | What |
|---|---|
| 0 | Addresses of four packets, one per lane, used in turn |
| 1 | GIF tag of a row: 16 points, color and place |
| 2 | Offsets of brightness and the two color differences |
| 3, 4, 5 | What a unit of brightness, of the first and of the second color difference adds to r g b |
| 6, 22 | Two tables with 16 rows (all rows, one field): x y = weights of two rows of color, z = brightness of the row, w = its color; both as addresses from top + 32 |
| top + 0 | x y: place of the block, 12.4 fixed point |
| top + 32 | Points: x = brightness, y z = color differences, integers from 0 to 255 |

There is one color value for 2 x 2 points; values between are interpolated in both directions. The last point of a row looks into the next block, 136
words further.

## VU0

Called with `vcallms`. All operands are registers. `ee_state` holds them. `M` is a matrix in vf4..vf7.

| Address | Function | In | Out |
|---|---|---|---|
| 0x000 | `vu0_transform_four` | M, vf8..11 | vf8..11 = M times each |
| 0x088 | `vu0_skin` | bone matrix vf8..11, for normals vf12..14, weight vf3.x, position vf4, normal vf6, sums vf5, vf7 | vf5 += weight * bone * position; vf7 the same for the normal; vf4 and vf6 = times weight |
| 0x0F0 | `vu0_bone` | M, vf8..11 | vf8..11 = M times each; vf12..14 = the first three with length 1; Q |
| 0x348 | `vu0_box_in_view` | M, box: half sides vf8..10, middle vf11 | vi2 = 0: completely inside. vf12..15 = the box times M |
| 0x4B0 | `vu0_box_out_of_view` | the same | vi2 not 0: all corners beyond one side |
| 0xCD0 | `vu0_skin_other` | as 0x088 with position vf1, normal vf15, sums vf2, vf16 | the same |

`vi2` has a bit for each side: 1 x > w, 2 x < -w, 4 y > w, 8 y < -w, 16 z > w, 32 z < -w.

Not set: registers that only held steps of the calculation (vf1 to vf3 in the box tests and 0x0F0, the accumulator, vi1, vi3, vi4, vi14, vi15, and the clip and
status flags). The game's code does not read them.

Part of the program, never started by the game, and not here: the routines at 0x258, 0x6E0, 0x7D0, 0xA50, 0xAF0, 0xB90 and 0xC30. `vu0_call` stops with a message for every address
that is not in the table.

## Kei's jacket

In his normal outfit Kei's raised knee can poke through the front of his jacket, and his dark undershirt through its sides and back. With `kei_jacket = yes` in the settings
`vu1_model` corrects both when drawing the picture. The game keeps its original joints and animation. With the option off or the Japanese disc in use, `Output::jacket` is empty.

**The knees.** The jeans and jacket have 48 triangle strips. The first vertex of each must match the expected order. The two cuffs, both sides of the waistband
and the collar (strips 0, 8, 17, 19 and 31) give the knee and hip positions and the direction of the torso. Each has extra checks on its corners.
The last 16 strips are the jacket panels and their piping. A mismatch stops the correction until the next outfit.

The front hem aims to clear the line from hip to knee by 1.5 model units. An upward fold clears less of a sloping thigh than a horizontal one.
Only the part of that fold along the surface normal counts towards clearance. The remaining push follows the normal. In a deep tuck the fold
shrinks so the combined shift stays within 2.5 model units. The texture coordinates fade the correction to zero towards the waist and sides.

**The back and sides.** The panels meet at seams where the same point has different texture coordinates. Moving the panels separately can open a gap.
Instead the renderer gives the undershirt, belt loop and waist of the jeans the depth of a point up to 1.2 model units farther from the camera.
The 15 consecutive strips of the shirt are identified by length and starting corners before the jeans are drawn. The last seven include the upper back,
which can show through the number when Kei turns. The offset fades towards the collar and stops lower in front to preserve the neck opening.
The offset on the jeans fades to zero above the cuffs and the loose middle of the belt loop gets half the offset.
The screen positions stay the same. A deeper fold can still show the shirt.

The test in `renderer/tests/jacket.cpp` checks both legs in synthetic poses, including a sloping thigh and a deep tuck. It compares the output words
for the shirt and jeans with the option on and off, through both drawing paths and at two projection scales.

## Arithmetic

Every program exists once. `vu_math.h` picks the arithmetic when it is compiled:

| Compiled with | Name | What |
|---|---|---|
| nothing | fast | SSE through `ee.h`. The caller sets MXCSR to truncate, flush to zero, denormals are zero (`\| 0xE040`) |
| `EE_EXACT` | exact | The console's arithmetic through `ee.h` |
| `VU_AS_RECORDED` | as recorded | **For the tests only.** Like the interpreter that made the recorded runs. MXCSR: truncate (`\| 0x6000`), nothing else |

The recorded runs come from an interpreter, not from a console. It differs from the console's arithmetic in the last bits, and `as recorded` copies that so that the
recorded sums can be reached:

- Multiplication is IEEE, truncated. The console's multiplier leaves out some of the lowest bits, so its result can be smaller by one unit, and a * b can differ
  from b * a.
- Addition is IEEE, truncated. The console's adder drops the bits of the smaller operand that do not fit.
- A multiply-add truncates twice, after the multiplication and after the addition, **as on the console**. But whether the result counts as zero, too small, too large or negative
  comes from one calculation with 64-bit floats, not from the truncated value.
- The largest number is 7F7FFFFF. On the console it is 7FFFFFFF, and numbers with the exponent 255 are ordinary numbers. This also holds for a division by zero.
- Minimum and maximum change denormal numbers to zero and limit the exponent 255. The console compares and keeps all bits.
- Division and roots are IEEE, truncated. The console's divider rounds in its own way.
- 1 / length of a vector of length 0 is 0. On the console it is the largest number.

In the exact form these programs therefore do **not** reach the recorded sums (about 6 of 10 recorded runs have other last bits), and that is right.

## Tests

`tests/run_tests.sh` builds and runs everything; its first lines say what it needs. It needs two things that are not here: the interpreter's sources, and the recorded runs or program
images. The images are used only by the interpreter in the test. Nothing in this folder contains or reads them.

- `test_runs` replays recorded starts, compares **all 16 KB of data memory and all packets, bit by bit**, and prints runs, same and different for every entry
  point and every command. In the form `as recorded` the results also have to have the recorded sums. In all forms they are compared with the interpreter; in the
  exact form with a copy that has the console's arithmetic (`reference/console_arithmetic.py`). The movie's registers that a later start reads are compared too.
- `-c 1` adds made inputs (`made_inputs.h`): recorded ones with changed numbers; one start for every command with random vertices, matrices and lights; movie
  blocks; 2,000 starts of each VU0 program; 200 of each particle program.
- In the fast form the numbers may differ, so only the count and size of the packets have to be the same, and it measures how far places on the screen are apart. In
  the recorded runs 869 of 517,808 places differ, all by 1/16 of a point. In the made inputs, which have much wilder triangles, 8 of 773,690 places
  differ by more, one of them by 550 points.
- `reference/standins/` has small replacements for headers that the interpreter includes, so that it can be compiled outside of its project.
- The sum over the packets in a recorded run (`packets_sum`) also covers the size of every packet, as 4 bytes before its data.

A made input has to be sensible: with a GIF tag that asks for more words than the program writes, a packet reaches into memory that the program is changing at that moment, and the result
depends on the console's timing. The recorded runs do not do this.

If a program gets something that it cannot handle (an unknown command, no vertices, a packet without an end), it stops with a message that names the routine.
