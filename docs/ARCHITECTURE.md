# Architecture

ae3-port runs Ape Escape 3's own code on Windows. The code is the C and C++ source of the matching decompilation
([ae3-decomp](https://github.com/Open-Ape/ae3-decomp)), compiled for the PC. Where the game talked to PlayStation 2
hardware, code of this repository takes over. Nothing imitates the console's processor. The player brings the disc.

This document says how the parts fit together and what each part promises to the others. If code and document disagree,
one of them has a bug.

## 1. The idea in five sentences

1. The game is compiled as 64-bit code with 4-byte addresses, so every structure keeps the layout it has on the PS2.
2. The game's memory lies at its PS2 addresses, and the data of the player's own executable is loaded there unchanged.
   Tables, strings and address constants in it work where they are.
3. At the PS2 address of every function stands a jump to the compiled function. So the 16,500 function addresses in the
   game's data work as well.
4. PS2 instructions that C cannot express are translated by rule, not by hand, and exist in an exact and a fast form.
5. The game's finished drawing lists go to a renderer for the PC's graphics card.

## 2. Parts

| Folder | What | Language |
|---|---|---|
| `tools/gamebuild/` | Turns one commit of the decompilation into the game image `game.elf` and its map `game.json` | Python, clang, lld |
| `game/ee/` | PS2 instructions: VU0, 128-bit integer, FPU; exact and fast | C++ |
| `game/vu/` | The programs of the two vector units: what turns the game's models into triangles | C++ |
| `game/shim/` | What the old compiler had built in, for the PC compiler | C headers |
| `game/fixes/` | Corrections that only the port needs, and PC versions of the functions that were assembly in the original | C++, patches |
| `runtime/` | The Windows program around the image: address space, loader, jumps, threads, services | C++20 (clang) |
| `host/` | Portable services: disc, pad, memory card, timing | C++20 |
| `renderer/` | Draws the game's lists | C++20, Direct3D 11 |
| `testboard/` | Runs single functions against recordings of the original and shows what is the same | C++20, Python |

The window the player starts is not here: [Open-Ape](https://github.com/Open-Ape/open-ape), the launcher for all ports of
Ape Escape games, is a project of its own.

`decomp.lock` names the commit of the decompilation that is built. The decompilation is read, never edited. A mistake in it
is corrected there, if all versions still match; otherwise the correction goes into `game/fixes/`.

## 3. Address space of the running program

An ordinary 64-bit Windows program, loaded above 4 GB. It takes these fixed ranges at start, before anything else runs.

| Range | What |
|---|---|
| `0x00100000`-`0x01FFFFFF` | Main memory of the game. The first part holds the jumps (section 5), then follow the data of the player's executable, `.bss` and the heap |
| `0x20100000`, `0x30100000` | The same memory a second and third time (the PS2's uncached views) |
| `0x70000000`-`0x70003FFF` | Scratchpad |
| `0x03000000`-`0x04FFFFFF` | The compiled game: code, and data that only exists here |
| `0x05000000`-`0x05FFFFFF` | Stacks of the game's threads |
| `0x06000000`-`0x060FFFFF` | Entry points of the runtime that game code can call |

Reads below `0x10000` (a null pointer with an offset) give 0, writes there do nothing; both are counted and logged. Any
other access outside these ranges is an error that names the function.

Windows checks the stack limits of a thread. While game code runs they describe the game's stack; every change between the
two worlds goes through one place in `runtime/`, which also saves the registers that Windows code expects to be kept.

## 4. From source to image (`tools/gamebuild/`)

Input: the commit in `decomp.lock`. No game file is needed to build the image.

1. **Text.** A short list of rules rewrites what a modern compiler cannot read: `long` (64 bits on the PS2), register
   pins, `<?` and `>?`, old constraint letters. Each rule has a test. A file that needs more gets a patch in `game/fixes/`.
2. **Compile to LLVM's intermediate form (IR),** target `x86_64-linux-gnux32`: 64-bit registers, 4-byte pointers, the
   calling convention of Linux. No optimisation yet.
3. **Collect.** Every definition with its type, every global, every name with its PS2 address (from the decompilation's
   `config/`).
4. **Rewrite the IR.** This is where everything that is true for the whole program is put right:
   - *One name per function.* A function with the PS2 address `X` is called `f_X`, whatever the source calls it.
   - *Calls go by register.* On the PS2 a call works if caller and callee agree about registers, not about types. If the
     type at a call differs from the definition, the builder makes an adapter that does what the registers did: argument
     by argument, integers and pointers in one row, floats in another, 128-bit values in the first row. It also covers
     results that travel through a hidden pointer. A register that the caller never set is passed as 0 and reported.
   - *Data lives in one place.* A variable, table, string or class table that has a PS2 address is taken from there, also
     if the source spells it out. The image holds only what has no address. All of it is one outside object plus an offset
     for the compiler, because names in the sources overlap and it must not assume otherwise.
   - *Exceptions.* The game's code cleans up when one passes through, but in 25 minutes of recorded play none was thrown.
     The clean-up is taken out; a function that does throw stops the program with its name.
   - *PS2 instructions.* Each `asm` statement and each function that was built into the old compiler becomes a call into
     `game/ee/` (section 6).
   - *Float arithmetic* becomes calls into `game/ee/` in the exact build, and stays as it is in the fast build.
5. **Compile and link** to `game.elf` at `0x03000000`. Calls between functions go to the names `c_X`. The normal link sets
   `c_X = f_X`. The link for the test board sets `c_X = X`, the PS2 address, so that every call passes the jump there and
   can be watched or answered.
6. **`game.json`**: for each function the PS2 address, image address, source file, type, what was adapted, and which
   pieces are missing. A missing piece is a jump to a routine that stops the program with the function's name.

A build is reproducible: same commit, same tools, same bytes. Results are cached by content, so a second build only does
what changed.

## 5. Jumps

At the PS2 address of each function in `game.json` the loader writes `jmp` (5 bytes; the shortest function has 8). It leads
to the compiled function, to a service of the runtime (section 7), or to the routine that reports a missing piece. The
pages with the jumps are then read-only and executable, and the data behind them is never executable.

## 6. PS2 instructions (`game/ee/`)

- `ee.h` has one small function per instruction, named after it (`ee_vadd`, `ee_pextlw`, `ee_madd_s`). Vectors are
  `float[4]`-vectors of the compiler, 128-bit integers travel in the same type.
- `asm2cpp.py` turns the text of an `asm` statement with its operands into one C++ function that calls `ee.h`. The same
  text with the same operand types gives the same function. Named VU registers that live from one statement to the next
  are fields of one register file.
- Two forms of the arithmetic, chosen when the image is built:
  - `exact`: bit for bit like the console: truncating, no infinities, the known deviations of its multiplier and divider.
    For the test board and for comparing logs.
  - `fast`: SSE with truncation and flushed denormals. For playing. Comparisons, minimum, maximum and conversions have the
    PS2's result here too, because the game relies on them (for example 0x7FFFFFFF as "infinitely far").
- Every function is tested against results recorded on a real PlayStation 2.

## 7. Services (`runtime/`)

About 360 functions of the game touch the hardware, nearly all of them in Sony's libraries. The runtime replaces them at
the level of the library function, by PS2 address: files and disc, memory card, pads, threads and semaphores, the picture
clock, graphics and sound output. A service gets its arguments the way the game passes them and answers like the original.
What is not there yet stops the program with a name; it never invents a result.

Threads are the game's own: one runs at a time, by priority, as on the console. So a run can be repeated exactly.

## 8. Test board

A recording holds the state before a call (32 MB of memory in shared pages, all registers), every call the function made
with its effect, and the state after it. The test board

1. loads the memory and the arguments,
2. calls the compiled function, with the jumps leading to "answer from the recording" or to the compiled callee,
3. compares result, order of calls with their arguments, and memory byte by byte. The function's own stack frame does not
   count.

"The same" means bit for bit with the exact build. A difference is never explained away: either the port is wrong, the
decompilation is, or the recording is, and the board says which function to look at.

## 9. Rules

- No file, text or number from the disc goes into this repository or into a download. The image is built from the
  decompilation alone, the data comes from the player's executable at run time.
- No behaviour is guessed. Where something is not known, the code says so and stops.
- The original's mistakes are kept by default and listed in `docs/original-mistakes.md`.
- Code from other projects keeps its license and is named in `CREDITS.md`.
