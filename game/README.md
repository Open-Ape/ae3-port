# game/

What the game's code needs on a PC. The code itself is not here: `tools/gamebuild/` takes it from
[ae3-decomp](https://github.com/Open-Ape/ae3-decomp), at the commit in `decomp.lock`, and builds it together with these files.

| | |
|---|---|
| [`ee/`](ee/README.md) | The PS2 instructions that C cannot express, as C++ functions, and the arithmetic of the console's float units |
| [`vu/`](vu/README.md) | The four programs that the game loads into the PS2's vector units, as C++: its whole model renderer, particles, movie colors and matrix maths |
| `shim/` | What the old compiler had built in, declared for the PC's compiler |
| `fixes/sources.txt` | Corrections of single sources, each with its reason. A source is named by the PS2 address of a function in it |
| `fixes/movies.cpp`, `assembly.s` | PC versions of functions that were assembly in the original |
| `fixes/ee_names.cpp`, `support.c`, `vu0_program.cpp`, `names.txt` | The arithmetic under the names that the build uses; what the compiler calls by itself; the programs of VU0 as the game starts them; addresses that the decompilation does not list |
| `data-map.json.gz` | Where the strings, tables and variables that the sources spell out lie in the game's data: addresses and hashes, no contents. `python -m gamebuild.data_map` makes it |

`decomp.lock`, `fixes/` and `data-map.json.gz` belong together: a new commit of the decompilation may need changes in all three. [tools/gamebuild/README.md](../tools/gamebuild/README.md) says how to
get there.
