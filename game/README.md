# game/

What the game's code needs on a PC. The code itself is not here: `tools/gamebuild/` takes it from
[ae3-decomp](https://github.com/Open-Ape/ae3-decomp), at the commit in `decomp.lock`, and builds it together with these files. They serve the American, the European and the Japanese version of the
game alike; only the data maps and the lists of constants are one for each.

| | |
|---|---|
| [`ee/`](ee/README.md) | The PS2 instructions that C cannot express, as C++ functions, and the arithmetic of the console's float units |
| [`vu/`](vu/README.md) | The four programs that the game loads into the PS2's vector units, as C++: its whole model renderer, particles, movie colors and matrix maths |
| `shim/` | What the old compiler had built in, declared for the PC's compiler |
| `fixes/sources.txt` | Corrections of single sources, each with its reason. A source is named by the PS2 address of a function in it, a header by its path |
| `fixes/movies.cpp`, `assembly.s` | PC versions of functions that were assembly in the original |
| `fixes/ee_names.cpp`, `support.c`, `vu0_program.cpp`, `names.txt` | The arithmetic under the names that the build uses; what the compiler calls by itself; the programs of VU0 as the game starts them; addresses that the decompilation does not list |
| `data-map.json.gz`, `data-map.SCES_536.42.json.gz`, `data-map.SCPS_150.96.json.gz` | Where the strings, tables and variables that the sources spell out lie in the data of the American, the European and the Japanese version: addresses and hashes, no contents. `python -m gamebuild.data_map` makes them |
| `data-places.json` | Where the data of the American version lies in the other two: addresses only. It is a part of `game.json`, because a mod can name any address. `python -m gamebuild.data_places` makes it |
| `mods/` | What mods need inside of the game: [`moments.c`](mods/moments.c) tells them when something happens, and [`best_times.c`](mods/best_times.c) keeps the best times in the normal saves as they are. Both together become `moments.o`, beside the game and not in it |
| `constants.json.gz`, `constants.SCES_536.42.json.gz`, `constants.SCPS_150.96.json.gz` | Where the numbers of calculations lie in the memory of the original: addresses only. The compiled game has them in its own code, so a mod that changes one there would change nothing, and with this list the port says so. `python -m gamebuild.constants` makes them |
| `files-of-discs.json.xz` | The names of the files on the three discs with their sizes and check sums, for the kit. `python tools/files_of_discs.py` makes it |

**All addresses in `fixes/` are those of the American version**, in names like `func_00402C58` too. The build moves them to where the same thing lies in the version that it is for
(`tools/gamebuild/versions.py`), so there is one correction for all three. The functions that are corrected or replaced here were compared: their machine code is the same in the three
programs, apart from addresses. Two corrections, both of the random numbers, change only the Japanese version, because only there those lines are compiled.

`decomp.lock`, `fixes/` and the data maps belong together: a new commit of the decompilation may need changes in all of them. [tools/gamebuild/README.md](../tools/gamebuild/README.md) says how to
get there.
