# Test board

Runs the compiled functions of the game against recordings of the original and shows which give the same result.

    testboard --image <folder with game.elf and game.json> --program <your SCUS_975.01> --recordings <folder> --out <folder>

| Option | Meaning |
|---|---|
| `--callees answer` | Calls to other functions are answered from the recording: tests each function alone. The default |
| `--callees run` | Calls go on in the compiled functions: tests a function with everything below it |
| `--rounding nearest` | Calculates floats like a PC, for recordings that were made that way. Only useful with an image built with `--arith fast` |
| `--function <address>` | Only this function (or all whose PS2 address starts so), with every detail, in one process |
| `--jobs <n>` | Processes at the same time, 1 to 8 |

The image has to be built with `--link board`, best with `--unset mark` too: then variables that no source sets hold the bytes 7D instead of 0,
and the board can say that a difference comes from one. The result is `board.json` for programs and `board.html` for people: one file that opens
with a double click, a square for each function of the game, and a list that can be searched.

**Recordings hold the game's memory. They, and the results, never go into this repository.**

[reape3](https://github.com/Open-Ape/reape3), which runs the original code from your own disc, makes them: with `PS2X_FNCHECK` it writes down every call of the functions that a file
names. The board reads format 2; older states of reape3 wrote format 1.

## What "the same" means

For every recording of the function: the calls it makes with their order and arguments, its result, all of the 32 MB of memory and the
scratchpad, and the registers of the vector unit that it sets are bit for bit the same. One recording that differs makes the function
different. A function that was not compared completely is never "the same": it is "the same, but not compared completely" or "cannot be
tested yet", with the reason. The board says nothing about inputs that were not recorded, and about code that the recorded calls do not
reach.

What needs a rule because the two machines differ:

- **The function's own stack frame** does not count. On the PS2 it lies in main memory, here on a stack of its own. What a callee writes
  into a variable of its caller goes to the same variable here: the board finds the pairs by the addresses that the two sides pass.
- **A jump at the end.** If a function ends with a direct jump to another one, the recorder saw no call; the calls of that function
  follow in the list. Here it runs as part of the function. The same is true for a function that calls itself.
- **Functions inside others.** If the code calls a function that the recording does not have at this place, it runs as well: the old
  compiler may have put its code into the caller. If the call is a mistake, what follows differs. The list says where this happened.
- **Helpers of the old compiler**: 64-bit and `double` arithmetic, and `memcpy` and `memset` for structures (`helpers` in `replay.cpp`, by their
  addresses). They are calls in the recording only. The page says how many were passed over.
- **Interrupts** came during some recorded calls, and the second processor sends the state of the controller. Counters that change at such
  moments (`counters` in `replay.cpp`) may be a little higher in the recording, except when the function that counts is replayed itself.
- **Variables of the image** start with the same content for every recording. A function that changes one is different: the original has
  written to the game's memory instead.
- **Registers without a value** hold 7E57BAD0 (the result of a function that returns none) or 7E5ABADA (everything else that nobody set).
  When the board finds such a value again, it says so: the source declares a function with too few arguments, or without its result.
  Memory that nobody has written holds 7D7D7D7D. A result that depends on it is chance on the console too: the original uses a variable
  before it is set, or copies the gaps of a structure.
- **Where a structure is put together.** In `x = f()` one compiler lets f write to x at once, the other to a place on the stack, and copies it.
  One passes the address of a copy, the other that of the original. Both are right if the compiled callee, which runs in the second
  replay (below), leads to the same end.

Which argument travels where stands in `game.json` (`in` and `out`, see [calling-convention.md](../docs/calling-convention.md)). For images without
that, the board takes it from the types. With `in` and `out`, a number of 32 bits has to fill its register, extended with its sign.

## What it cannot see

- **What its own variables held** at the moment when a function passes their addresses to another one. The recording does not have it, and
  of what the callee writes there it has only the bytes that changed. The board replays such a function a second time with the
  compiled callees, which use the content and write all of it. Each of them has to give the recorded result and leave the recorded memory.
  If that gives the same, the comparison is complete, also if the first replay was different. If only the first replay is the same, the
  function is "the same, but not compared completely", with what happened the second time: the callees do not run here, or something
  differs. **Read the second kind.** Most are gaps of structures, but a variable that the function forgets to set, or fills wrongly, shows only
  there: that is how the comparison of names by half of their letters was found (002B4904 in 0029BCF8), and two variables of the wrong
  size (00280544, 002805B8).
- **Arguments on the stack,** of functions with more than eight, and behind the eighth of functions like `printf`. They are not in the recording,
  so here too the compiled callee shows whether they are right. For functions with more than eight, the second replay alone decides.
- **What a function leaves that says it has no result.** More than half of the functions are `void`. The recording has some number in v0
  for them too, and the board does not compare it. If a caller uses it, the recordings of the caller show a wrong one only in the
  second replay.
- **Memory between the start and the end.** The recording has the memory at both ends, and what each callee changed. A value that is
  stored before a call and overwritten later leaves no trace. `--callees run` notices a mistake there if a callee uses the value.
- **What lies above a number in the vector unit.** A number of 32 or 64 bits that is put into a register of 128 bits leaves the rest to chance on
  the console; here it is 0. If only that part differs, the function is "not compared completely".
- **Registers of the vector unit that the old compiler chose** for vectors in between. They stay as they were here. If the original leaves
  something in one, it can be such a leftover or a missing statement: "not compared completely". With `--callees run` that is true for all of
  these registers, because what the callees leave is missing as well.
- **The hardware and the kernel.** Accesses to them are not in a recording. A function that makes one here cannot be tested; one that should
  make it and does not is not noticed. Changes that callees make in the kernel's memory are left out.
- **More arguments than the callee's type has,** and of a narrow argument more than its own bits. If the source declares too few arguments,
  the recordings of the callee show it.
- **Registers that no call keeps:** HI, LO, SA, the flags and the accumulator of the FPU.
- **Mistakes without an effect,** such as a missing store of a value that is there already.

## Files

| File | What |
|---|---|
| `main.cpp` | Options; hands the recordings to worker processes with the lowest priority |
| `replay.h` | One recording on one function: the comparison |
| `recording.h` | Reads recordings (format 2: registers, VU0, scratchpad; memory in shared 4 KB pages) |
| `signature.h` | Which argument travels where, on the PS2 and here |
| `page.h`, `page.html` | The results as a table and as a page |
| `tests/` | Made-up recordings with and without mistakes, for a tiny game |

Build and test it as the [runtime](../runtime/README.md), with `testboard` instead of `runtime` in the paths. The runtime is built with it.
