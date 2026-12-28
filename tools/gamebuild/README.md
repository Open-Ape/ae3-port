# gamebuild

Makes the game image `game.elf` and its map `game.json` from the sources of the decompilation, for each of the three versions of the game. No file of the
game is needed. [ARCHITECTURE.md](../../docs/ARCHITECTURE.md), section 4, explains the design.

Two files for mods lie beside them: `moments.o`, the code of the port that tells a mod when something has happened in the game (`game/mods/`), and
`facts.json.xz`, what the [kit for makers of mods](../modkit/README.md) knows about this version: names, addresses, types, and how each function is called.

    cd tools
    python -m gamebuild --decomp <tree of the commit in decomp.lock> --version SCES_536.42 --out <folder outside of the repository>

| Option | Meaning |
|---|---|
| `--version <program>` | The version of the game, by the name of the program on its disc: `SCUS_975.01` (American, without this option), `SCES_536.42` (European), `SCPS_150.96` (Japanese) |
| `--arith fast` / `exact` | Float arithmetic of the PC, or bit for bit that of the PS2 |
| `--link game` / `board` | Calls go straight to the functions, or over the jumps at the PS2 addresses: so for playing (`gamebuild.commit` does it by itself) and for the test board |
| `--unset zero` / `mark` | What a variable holds that no source sets: 0, or the bytes 7D. The test board recognises the mark, so an image for it is built with `--link board --unset mark` |
| `--only <text>` | Only sources whose name contains the text, or one function by its name or PS2 address |
| `--cache <folder>` | Intermediate results, `<out>/cache` by default. The fast and the exact build can share one, and so can the three versions |
| `--data-map <file>` | Where the game's data lies, by default the file in `game/` for this version |
| `--keep` | Keeps the changed IR next to each object in `<cache>/obj/`, for reading |
| `--jobs <n>` | Compilers at the same time, 12 by default. They run with low priority |

Needs Python 3.12 and LLVM (clang, lld, llvm-cxxfilt; `GAMEBUILD_LLVM` names the folder if it is not found). Tests:
`python -m unittest discover -s gamebuild/tests -t .`

The build always writes an image if it can. It ends with 1 if it has not found everything that it looked for: a source that does not compile, a
correction that fits nowhere, data that a source no longer has, a function that `config/` lists and no source defines, a call that leads nowhere. `reports/problems.txt` says what.

## Three versions of the game

The port has one image for each disc and loads the one that fits. All three come from the same sources: what is not the same everywhere stands behind a switch there
(`VERSION_SCES_53642`, `VERSION_SCPS_15096`; nothing for the American version). About 1,050 of the 21,000 sources can see such a switch, themselves or in a header.
They are compiled again for the version; the first step takes the others from the cache.

**Names carry American addresses.** `func_00159B68` lies at 00159C8C on the European disc, and somewhere else again on the Japanese one. `versions.py` reads
from the decompilation's `config/<version>.map.txt` and `config/<version>.symbol_addrs.txt` where. From there on the build only knows addresses of the version that it is for: `f_XXXXXXXX`,
the keys of `game.json`, the reports and the messages of the checks. What people write by hand stays American everywhere, once for all versions, and is moved:
`game/fixes/`, `known-interfaces.txt`, `--only`, and the addresses that the runtime and the scripts for playing know. For those two `game.json` holds the same tables:

| `places` in `game.json` | |
|---|---|
| `text`, `data` | `[["00122F58", 288], ...]`: from this American address on, everything lies so many bytes further on. `null`: these functions have no equal |
| `single` | `{"American address": "address here"}` for what does not lie where the first two say. It is looked at first |

They are empty in the American image. `Version.of_image()` reads them again.

The parts for the functions come from the decompilation, those for the data from `game/data-places.json`. The decompilation has such parts for the data too, but they are
only sure where its sources name something, and a mod can name any address. `data_places.py` says how the better ones are found, and how well they fit.

**What a version does not have.** 211 functions of the American version are not in the Japanese one, although their sources are. `passes.of_this_version` leaves them out
before anything else happens. If something called one of them, it would show as a missing piece and in `reports/problems.txt`. Functions that only the Japanese version has
are called `func_JP_XXXXXXXX`, with the address there.

**`gp`** holds another number in each version. The sources that ask for the register get it as `__EE_GP` (`game/shim/ee_shim.h`), `game/ee/asm2cpp.py` as `--gp`.

## A new commit of the decompilation

    python -m gamebuild.commit --repository <clone> --commit <hash> --work <folder> --version <program> --objects <compiled tree> --program <file of that name>

takes the sources of the commit out of the clone, builds the image for this version, makes its data map again, builds what that changes, and checks the result. Run it once for each
version with the same `--work`: the images are `image/`, `image-SCES_536.42/` and `image-SCPS_150.96/` in it, the logs have the same endings, and most of the first step is done only once.
`game/data-places.json` and `game/constants*.json.gz` stay as they are, because they say something about the programs on the discs and nothing about the sources. The
last two options need private files and may be left out:

- `--objects` is the same commit compiled with the original compilers for this version (`tools/build.sh` there, with `VERSION=<program>` for the European and the Japanese one), with the
  player's executable in its `baserom/`. Without it the present map is used. If a commit only gives names to things, the map still fits; what does not is counted.
- `--program` is the executable from the disc of this version. The three checks compare the image with it.

**Nothing here depends on the names that the decompilation gives to functions, files, variables or classes**, because they get better every week.
Corrections name a source by the PS2 address of a function in it, the data map knows addresses and hashes, and names in the texts of corrections are
written as `{0029023C}`. Use addresses for everything new, too. Then write the commit into `decomp.lock`.

The build ends with a hash of the code and data of the image, without its table of names (`link.loaded`). A commit that only gives other names to functions, files and
variables gives the same hash as the one before: then the image is the same, and nothing has to be tested again. A class with a new name can change the hash, because
the text of its type description (`_ZTS`) lies in the image; `game.json` then still has the same size, `in` and `out` for every function.

**Is it right?** In this order, because each step finds less and costs more:

1. `reports/problems.txt` is empty, and `reports/calls.txt` has no more lines than before.
2. `check_interfaces.py` and `check_pointers.py`: no line that is not in `known-interfaces.txt`. Its addresses are American and are moved for the other two versions.
3. `check_code.py`: no function that only calls itself, no new line about the order of calls.
4. The [test board](../../testboard/README.md) with recordings of the original.
5. The game itself: the same recorded buttons (`--input`) with the old and the new image. The log has to name the same files at the same times, up to a place where
   something is right now that was wrong before. `--pictures` shows what.

For the commit in `decomp.lock` this is what they say:

| | American | European | Japanese |
|---|---|---|---|
| Hash of the image | `e88f77ea53437cc8` | `d8ca1b82221c6815` | `a2c52350c9c0ebec` |
| Functions of the original, and those that are missing in the image | 27,163, 5 | 27,163, 5 | 26,985, 5 |
| `reports/problems.txt`, sources that do not compile | none | none | none |
| Calls that do not fit | 1 | 1 | 5 |
| `check_interfaces.py`: lines, new ones | 12, 0 | 12, 0 | 12, 0 |
| `check_pointers.py`: lines, new ones | 64, 0 | 64, 0 | 63, 0 |
| `check_code.py`: only call themselves / other calls / other order / constant beside the original's | 0 / 395 / 15 / 4 | 0 / 395 / 15 / 3 | 0 / 389 / 15 / 3 |

The four Japanese calls that do not fit were compared with the machine code by hand; the game does the same in all of them:

- `0035DC24` passes nothing in a2 and a3 to `00252D40`. Nor does the original. That function hands them on to one that has two parameters fewer in the Japanese version and never looks at them.
- `001E9670`, `001EB6E4` and `001EB740` hand on the result of a function that has none. Each has one caller, and none of the three callers looks at it.

`check_code.py` names two functions there that the American version does not have in its list, both harmless: `001E3270` has the old compiler's
helpers for numbers of 64 bits in the original, where the PC has instructions of its own, and `0020359C` (Japanese address) copies 20 bytes with a call of memcpy.

## Steps and modules

| Step | Module |
|---|---|
| Which files, with which options | `sources.py` |
| Corrections for single sources from `game/fixes/sources.txt` | `fixes.py` |
| Rules for the text, one function each | `textrules.py` |
| clang without optimisation, second try with more rules if clang names a known problem. The front end runs for 32-bit SPARC, because that keeps structures visible; the code is still made for x86-64. A second look at every source with derived classes: the old compiler puts members into the gap at the end of a plain base structure, clang does not | `frontend.py` |
| Arithmetic with float constants, rounded like the old compiler's | `folding.py` |
| Names and PS2 addresses | `symbols.py`, `mangling.py` |
| Where the same things lie in the other two versions, and which sources are different there | `versions.py`, `sources.for_version` |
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
| Numbers that the compiled game has in its own code: a mod that changes them in the memory would change nothing, so `game.json` lists where they lie | `constants.py` |
| Where data lies in the European and the Japanese version | `data_places.py` |
| What the kit for makers of mods has to know | `kit_facts.py` |
| Program code that joins a finished image: `game/mods/` here, and mods in the exact form in the kit | `alone.py`, `moments.py` |
| What such code believes about the functions of the game, compared with what the build knows, and what two of its sources take at once. The kit takes the same for every mod | `agree.py` |
| The order of all this, and the cache | `build.py` |
| Where clang and lld are, and how they run | `toolchain.py` |
| From a commit to a checked image | `commit.py` |

Tools for developers that read private files and are no part of the build:

| Tool | What it says |
|---|---|
| `data_map.py` | Makes the data map of a version, see below |
| `check_interfaces.py`, `r5900.py` | Which registers every function of the original reads, returns and writes through, from its machine code alone and through all calls, and where the image says something else. Needs `rabbitizer` |
| `check_pointers.py` | Calls through pointers that lack an argument which the original has in its register. Needs `rabbitizer` |
| `check_code.py` | The calls, their order and the float constants of every function, against the original's machine code |
| `check_coverage.py` | Which functions of the original are missing: 5 in each version, see below |
| `constants.py` | Finds the numbers in the program of the original that `game.json` has to list, and writes `game/constants*.json.gz`: addresses only |
| `data_places.py` | Makes `game/data-places.json` out of the programs of the three discs: addresses only |

The checks have found mistakes that no message had shown, so run them after a new commit of the decompilation and after every change that has to do with
names, constants, order or calls.

A new change to the IR is a function in `passes.py` that takes the module and the context, a line in `run()`, and a test.
What it has to know about other modules is collected in `facts.collect()` and asked through `Program`; `Program.view()` has to
name it, because the cache key of a module is made from the view.

## What is in the image

| Name | Meaning |
|---|---|
| `f_XXXXXXXX` | The function with the PS2 address X in this version |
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
game compares and stores their addresses. So the image takes them from there. A data map says for each source which item lies at which address: `game/data-map.json.gz` for the
American version, `game/data-map.SCES_536.42.json.gz` and `game/data-map.SCPS_150.96.json.gz` for the others. A source is the address of its first function, an item is a hash of what it
holds, and all addresses are those of the version; there are no names and no contents. `commit.py` makes the file, or by hand:

    python -m gamebuild --decomp <tree> --version <program> --out <build> --data-map none              (writes <build>/data/items.json.z)
    python -m gamebuild.data_map <build> <tree compiled with the original compilers for this version>

The compiled tree needs `tools/`, `config/`, the executable in `baserom/<program>`, and the objects in `build/obj/`, or in `build/<program>/obj/` for the European and the Japanese version. Only the
sources that have items need an object, 549 of some 21,000 (569 in the Japanese version): `<build>/data/items.json.z` names them. An object that is not there costs the addresses of its source and nothing else.
The second line writes the file and lists what has no address (`<build>/data/without-address.txt`). Then build again. What stays in the image is
never seen by the game: first values of variables that the old compiler wrote in another way, texts in dead code. The only variables in the
image are the registers of the vector unit (`ee_state`).

23 functions that were assembly in the original have a PC version: five in `game/fixes/assembly.s`, and those of the movie library in
`game/fixes/movies.cpp`. The other five are missing pieces, and the runtime takes their place: the start of the program and the kernel's handlers for faults.

A missing piece hands its name to the runtime at `runtime_missing` (in `edi`) and does not come back. Missing data has an address in a
range that is never mapped. `game.json` lists both with the reason.
