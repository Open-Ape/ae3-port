# gamebuild

Makes the game image `game.elf` and its map `game.json` from the sources of the decompilation. No file of the game is
needed. [ARCHITECTURE.md](../../docs/ARCHITECTURE.md), section 4, explains the design.

    cd tools
    python -m gamebuild --decomp <tree of the commit in decomp.lock> --out <folder outside of the repository>

| Option | Meaning |
|---|---|
| `--arith fast` / `exact` | Float arithmetic of the PC, or bit for bit that of the PS2 |
| `--link game` / `board` | Calls go straight to the functions, or over the jumps at the PS2 addresses, for the test board |
| `--unset zero` / `mark` | What a variable holds that no source sets: 0, or the bytes 7D. The test board recognises the mark, so an image for it is built with `--link board --unset mark` |
| `--only <text>` | Only sources whose name contains the text, or one function by its name or PS2 address |
| `--cache <folder>` | Intermediate results, `<out>/cache` by default. The fast and the exact build can share one |
| `--data-map <file>` | Where the game's data lies, `game/data-map.json.gz` by default |
| `--keep` | Keeps the changed IR next to each object in `<cache>/obj/`, for reading |
| `--jobs <n>` | Compilers at the same time, 12 by default. They run with low priority |

Needs Python 3.12 and LLVM (clang, lld, llvm-cxxfilt; `GAMEBUILD_LLVM` names the folder if it is not found). Tests:
`python -m unittest discover -s gamebuild/tests -t .`

The build always writes an image if it can. It ends with 1 if it has not found everything that it looked for: a source that does not compile, a
correction that fits nowhere, data that a source no longer has, a function that `config/` lists and no source defines, a call that leads nowhere. `reports/problems.txt` says what.

## A new commit of the decompilation

    python -m gamebuild.commit --repository <clone> --commit <hash> --work <folder> --objects <compiled tree> --program <SCUS_975.01>

takes the sources of the commit out of the clone, builds the image, makes `game/data-map.json.gz` again, builds what that changes, and checks the result. The
last two options need private files and may be left out:

- `--objects` is the same commit compiled with the original compilers (`tools/build.sh` or `tools/prepush.sh` there), with the player's executable in its
  `baserom/`. Without it the present map is used. If a commit only gives names to things, the map still fits; what does not is counted.
- `--program` is the executable. `check_interfaces.py` compares with it how all functions are called.

**Nothing here depends on the names that the decompilation gives to functions, files, variables or classes**, because they get better every week.
Corrections name a source by the PS2 address of a function in it, the data map knows addresses and hashes, and names in the texts of corrections are
written as `{0029023C}`. Use addresses for everything new, too. Then write the commit into `decomp.lock`.

The build ends with a hash of the code and data of the image, without its table of names (`link.loaded`). A commit that only gives other names to functions, files and
variables gives the same hash as the one before: then the image is the same, and nothing has to be tested again. A class with a new name can change the hash, because
the text of its type description (`_ZTS`) lies in the image; `game.json` then still has the same size, `in` and `out` for every function.

**Is it right?** In this order, because each step finds less and costs more:

1. `reports/problems.txt` is empty, and `reports/calls.txt` has no more lines than before.
2. `check_interfaces.py` and `check_pointers.py`: no line that is not in `known-interfaces.txt`.
3. `check_code.py`: no function that only calls itself, no new line about the order of calls.
4. The [test board](../../testboard/README.md) with recordings of the original.
5. The game itself: the same recorded buttons (`--input`) with the old and the new image. The log has to name the same files at the same times, up to a place where
   something is right now that was wrong before. `--pictures` shows what.

## Steps and modules

| Step | Module |
|---|---|
| Which files, with which options | `sources.py` |
| Corrections for single sources from `game/fixes/sources.txt` | `fixes.py` |
| Rules for the text, one function each | `textrules.py` |
| clang without optimisation, second try with more rules if clang names a known problem. The front end runs for 32-bit SPARC, because that keeps structures visible; the code is still made for x86-64. A second look at every source with derived classes: the old compiler puts members into the gap at the end of a plain base structure, clang does not | `frontend.py` |
| Arithmetic with float constants, rounded like the old compiler's | `folding.py` |
| Names and PS2 addresses | `symbols.py`, `mangling.py` |
| Reading and writing IR | `ir.py` |
| What the whole program knows: who defines what | `facts.py` |
| Where the PS2's compilers put arguments and results | `convention.py` |
| How each function is called, and what goes through it without its knowledge | `signatures.py` |
| Calls and definitions rewritten for these places, and compared | `calls.py` |
| Pointers to member functions in the form that the game's data has | `members.py` |
| The old compiler's order of work in assignments and arguments. A source fails if something would be used before it is filled | `order.py` |
| Results of asm statements that fill a whole register although the source takes them for an `int`, as in comparisons of 128 bits | `wide.py` |
| Strings, tables and variables of the sources, found again in the game's data | `data.py`, `data_map.py` |
| The changes to the IR of a module, in a fixed order | `passes.py` |
| PS2 instructions from `game/ee/`, and the programs of VU0 from `game/vu/` | `eelib.py` |
| Missing pieces and the linker | `link.py`, `elf.py` |
| `game.json` and the lists in `<out>/reports/` | `report.py` |
| The order of all this, and the cache | `build.py` |
| Where clang and lld are, and how they run | `toolchain.py` |
| From a commit to a checked image | `commit.py` |

Tools for developers that read private files and are no part of the build:

| Tool | What it says |
|---|---|
| `data_map.py` | Makes `game/data-map.json.gz`, see below |
| `check_interfaces.py`, `r5900.py` | Which registers every function of the original reads, returns and writes through, from its machine code alone and through all calls, and where the image says something else. Needs `rabbitizer` |
| `check_pointers.py` | Calls through pointers that lack an argument which the original has in its register. Needs `rabbitizer` |
| `check_code.py` | The calls, their order and the float constants of every function, against the original's machine code |
| `check_coverage.py` | Which functions of the original are missing: 5, see below |

The checks have found mistakes that no message had shown, so run them after a new commit of the decompilation and after every change that has to do with
names, constants, order or calls.

A new change to the IR is a function in `passes.py` that takes the module and the context, a line in `run()`, and a test.
What it has to know about other modules is collected in `facts.collect()` and asked through `Program`; `Program.view()` has to
name it, because the cache key of a module is made from the view.

## What is in the image

| Name | Meaning |
|---|---|
| `f_XXXXXXXX` | The function with the PS2 address X |
| `c_XXXXXXXX` | Where calls to it go: `f_X`, or X itself with `--link board` |
| `ps2` | Address 0. All data of the game is written as `ps2` + address, never as a variable of its own: two names may lie side by side or overlap, and the optimizer must see that |
| `ee_asm_<key>` | One asm statement. The key is made of its text and types |
| `ee_add_s` ... | Arithmetic, `game/fixes/ee_names.cpp` |

**Calls.** The arguments of a function travel in fixed places, one for each register of the PS2: a0 to t1 in rdi, rsi, rdx, rcx, r8,
r9, f12 to f19 in xmm0 to xmm7, v0 in rax, f0 in xmm0, and so on. The types of the source do not matter for this.
[calling-convention.md](../../docs/calling-convention.md) has the whole table, the PS2's rules and how they were found. Only the
functions of `game/ee/` keep the convention of the PC. `game.json` lists the places of each function (`in`, `out`), and
`reports/calls.txt` the calls that leave something out: the work list for corrections in the decompilation.

The address of a function as a value (a callback, an entry of a table) is the PS2 address, where the loader puts a jump. So it is
the same number as in the game's own data.

**Where today's C++ means something else.** The sources were matched with GCC 3.2, so what counts is what that compiler does. Each case is a rule with a test:
the order of work (`order.py`), 128-bit comparisons in an `int` (`wide.py`), `(const T &)x`, which only looks at x in another way and never calls a constructor
(`textrules.reference_casts`), the layout of derived classes (`textrules.open_bases`), and the place of a constant in a product: `0.5f * x` is `x * 0.5f` there, and the
PS2's multiplier has another last bit for the two (`passes.float_operations`). All of these were compared with the old compiler itself.

**Room on the stack.** The old compiler gave every variable that lives in memory 16 bytes at least, and structures and arrays a multiple of 16. A source that
declares a list of 8 bytes and hands it to a function that writes 9 still matched, because nothing was behind it. Here the next variable would be there. So every
variable whose address leaves its function has the same room as in the original (`passes.room_on_the_stack`).

**Addresses of 16 bytes.** `lq` and `sq` ignore the lowest four bits of an address; a PC stops if they are not 0. So the image clears them wherever a source
loads, stores or copies 16 bytes through a pointer. For everything smaller it promises the compiler no more than the natural alignment (`passes.quadwords`).

**What the compiler decides silently.** A variable that nothing sets is 0 here; on the PS2 it was what a register held.
`reports/unset-variables.txt` lists those that are read. A division by 0 gives the PS2's numbers in the folders that were built with
`-mno-check-zero-division` and stops the program in the others, as in the original.

Functions, tables and strings without a PS2 address stay inside their module, because different sources use the same name
for different things. `reports/data-without-address.txt` lists the data.

**Data that the sources spell out.** Strings, constant tables, class tables and static variables exist in the game's data as well, and the
game compares and stores their addresses. So the image takes them from there: `game/data-map.json.gz` says for each source which
item lies at which address. A source is the address of its first function, an item is a hash of what it holds; there are no names and no
contents. `commit.py` makes the file, or by hand:

    python -m gamebuild --decomp <tree> --out <build>              (writes <build>/data/items.json.z)
    python -m gamebuild.data_map <build> <tree compiled with the original compilers>

The second line writes the file and lists what has no address (`<build>/data/without-address.txt`). Then build again. What stays in the image is
never seen by the game: first values of variables that the old compiler wrote in another way, texts in dead code. The only variables in the
image are the registers of the vector unit (`ee_state`).

23 functions that were assembly in the original have a PC version: five in `game/fixes/assembly.s`, and those of the movie library in
`game/fixes/movies.cpp`. The other five are missing pieces, and the runtime takes their place: the start of the program and the kernel's handlers for faults.

A missing piece hands its name to the runtime at `runtime_missing` (in `edi`) and does not come back. Missing data has an address in a
range that is never mapped. `game.json` lists both with the reason.
