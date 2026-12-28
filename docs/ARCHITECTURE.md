# Architecture

ae3-port runs Ape Escape 3's own code on Windows. The code is the C and C++ source of the matching decompilation
([ae3-decomp](https://github.com/Open-Ape/ae3-decomp)), compiled for the PC, once for each of its three versions. Where the game talked to PlayStation 2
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
| `common/` | One header for all parts: what a player's game goes on after, and where a test ends | C++20 |
| `runtime/` | The Windows program around the image: address space, loader, jumps, and the console that the game sees: kernel, registers, time | C++20 (clang) |
| `services/` | What the console's second processor does for the game: disc, archive files, controllers, memory cards | C++20 |
| `sound/` | The game's sound driver and the sound chip | C++20 |
| `ipu/` | The picture chip that decodes the movies | C++20 |
| `platform/` | Controllers, sound device and settings of the PC | C++20 |
| `renderer/` | Draws the game's lists, exactly or with the graphics card, and shows the picture | C++20, Direct3D 11 |
| `host/` | First versions of disc reader, controller, memory card and timing, with their tests. The program has its own now | C++20 |
| `testboard/` | Runs single functions against recordings of the original and shows what is the same | C++20 (clang) |

Together they make one program, `ae3-port.exe`, and beside it the compiled game, once for the disc of each region (section 11). [Open-Ape](https://github.com/Open-Ape/open-ape), the launcher
for all ports of Ape Escape games, gets both and starts them; it is a project of its own, and the port runs without it.

`decomp.lock` names the commit of the decompilation that is built. The decompilation is read, never edited. A mistake in it
is corrected there, if all versions still match; otherwise the correction goes into `game/fixes/`.

## 3. Address space of the running program

An ordinary 64-bit Windows program, loaded above 4 GB. It takes these fixed ranges at start, before anything else runs. Proton, which runs Windows programs on Linux, puts blocks of its own there first; then the
port goes on in a second program file, `ae3-port-wine.exe`, with the same code and a header that makes Proton keep the low addresses free ([`tools/for_wine.py`](../tools/for_wine.py)).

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

The versions of the game come from the same sources: `--version` chooses the branches for one of them and its addresses (section 11).

1. **Text.** A short list of rules rewrites what a modern compiler cannot read, or reads in another way than the old one: `long` (64 bits on the PS2),
   register pins, `<?` and `>?`, old constraint letters, casts to references. Each rule has a test. A file that needs more gets a correction in
   `game/fixes/sources.txt`, with its reason.
2. **Compile to LLVM's intermediate form (IR),** target `x86_64-linux-gnux32`: 64-bit registers, 4-byte pointers, the
   calling convention of Linux. No optimisation yet.
3. **Collect.** Every definition with its type, every global, every name with its PS2 address (from the decompilation's
   `config/`).
4. **Rewrite the IR.** This is where everything that is true for the whole program is put right:
   - *One name per function.* A function with the PS2 address `X` is called `f_X`, whatever the source calls it.
   - *Calls go by register.* On the PS2 a call works if caller and callee agree about registers, not about types. So each
     register of the PS2 has one fixed place here, and all functions and calls of the image use these places, whatever
     their source says about types ([calling-convention.md](calling-convention.md)). Calls through tables of functions fit
     by themselves, and a recording can be replayed register by register. A register that the caller never set is passed
     as 0 and reported.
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
   pieces are missing; which version this is, and where the American addresses lie in it. A missing piece is a jump to a routine that stops the program with the function's name.

A build is reproducible: same commit, same tools, same bytes, on Windows and on Linux. GitHub makes the images for every change, so everybody can compare
those in a download with them ([BUILDING.md](BUILDING.md)). Results are cached by content, so a second build only does what changed.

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
    Four numbers at a time, so it costs little: this is the usual form.
  - `fast`: SSE with truncation and flushed denormals. For slow machines. Comparisons, minimum, maximum and conversions have the
    PS2's result here too, because the game relies on them (for example 0x7FFFFFFF as "infinitely far").
- Every function is tested against results recorded on a real PlayStation 2.

## 7. The console around the game

Sony's libraries are part of the game's program. They were recovered like the rest and run as they are. Below them are
three doors, and only there does this repository answer:

1. **Kernel calls** (`runtime/`): threads, semaphores, interrupt handlers. The library has one small function for each,
   and at its PS2 address stands a way out.
2. **Hardware registers** (`runtime/`, `ipu/`, `renderer/`): timers, DMA, graphics, the picture chip. They are not memory
   here, so an access raises an exception, and the register answers. No function has to be replaced for that. A drawing
   list that the game starts goes to `renderer/`.
3. **The second processor** (`services/`, `sound/`): the PS2 has another processor for disc, controllers, memory cards and
   sound, and its programs lie on the disc as modules. They are written anew in C++ with the same answers, checked
   against the originals with hundreds of thousands of calls. `runtime/second_processor.h` is the contract between the
   two sides.

What is not known here ends a test with its name. A player's game goes on where the console would do nothing, or where the least that is possible can do no harm; the log
then has a line about it. A result is never invented in silence.

Threads are the game's own: one runs at a time, by priority, as on the console. Time is counted in cycles of the console and
not read from Windows. So the same input gives the same run, to the cycle.

## 8. The program (`runtime/program/`, `platform/`)

- **Which game.** The name of the program on the disc says which version it is, and its check sum whether it is whole (`which_disc.h`). The compiled game is taken from the folder
  with that name. The version also decides how long a field is, 1/59.94 or 1/50 of a second, and how many lines a picture has.
- **Folders.** `ae3-port.ini` has all settings, with an explanation for each. The memory cards are ordinary folders, one file for each file of a save. Each start gets a folder of its own in
  `logs/`.
- **A run can be repeated.** What the game sees depends on five things only: the disc, the few settings that change the game (the log names those that are on), the date at the start, the memory cards, and the buttons in each field. The folder of a start keeps the
  last three, and its log names the disc. So a stop that somebody reports can be repeated here, and after a stop the player can go on: the start is gone through once more, as fast as the PC can, and the player takes
  over a few seconds before its end.
- **Threads.** The game runs on one. A second one walks through its drawing lists, a third one hands them to the graphics card; the window, the sound device and each controller have their
  own. None of them can change what the game sees: everything that it can learn from a list is found before the list is handed over
  ([renderer/README.md](../renderer/README.md#a-thread-of-its-own)).
- **If something is wrong,** the player gets one sentence in a window, and the log has the rest: the place in the game with the names of the decompilation, the functions on the stack
  of every thread, and the last calls.

## 9. Test board

A recording holds the state before a call (32 MB of memory in shared pages, all registers), every call the function made
with its effect, and the state after it. The test board

1. loads the memory and the arguments,
2. calls the compiled function, with the jumps leading to "answer from the recording" or to the compiled callee,
3. compares result, order of calls with their arguments, and memory byte by byte. The function's own stack frame does not
   count.

"The same" means bit for bit with the exact build. A difference is never explained away: either the port is wrong, the
decompilation is, or the recording is, and the board says which function to look at.

## 10. Rules

- No file of the disc goes into this repository or into a download, and no picture, sound, movie, dialogue, table or level from one. The
  image is built from the decompilation alone. So it has the numbers and short names that stand in the game's functions, and nothing else
  of the game's data: that comes from the player's executable at run time.
- No behaviour is guessed. Where something is not known, the code says so and stops.
- The original's mistakes are kept by default and listed in `docs/original-mistakes.md`.
- Code from other projects keeps its license and is named in `CREDITS.md`.

## 11. Three versions of the game

The American (`SCUS_975.01`), the European (`SCES_536.42`) and the Japanese version (`SCPS_150.96`) are three programs: some functions differ, some exist in one of them only, and nearly
everything lies at other addresses. No program for one of them can run with the data of another. So there is one image for each, as [OpenRAC](https://github.com/OpenRAC/OpenRAC) does it, and
the runtime loads the one for the disc. No image needs a second disc.

- **Sources.** The decompilation has one tree for all three. What differs stands behind a switch in the source, and the names in it carry American addresses. Its `config/` says where
  those lie in the other versions. `tools/gamebuild/versions.py` reads that, and `game/data-map*.json.gz` is the data map of each version.
- **Addresses.** What people write by hand has American addresses everywhere: corrections in `game/fixes/`, and the places that the runtime has to know. The build translates the first, and
  `game.json` brings a table for the second (`places`, `Places::here()` in `runtime/image.h`).
- **The console around it.** A European console makes 50 fields a second with 312.5 lines, the others 59.94 with 262.5 (`runtime/clock.h`). The Japanese disc has an older module for the archive files
  (`file.irx`). Its few differences are in `services/file3*`.
- **Something from another disc.** With the American disc a player may take voices, monkeys and texts from an image of one of the others (`runtime/program/regional_disc.h`). The game does not know of it: its disc
  service sees the American disc with a changed list of files, and the other files behind its end.
