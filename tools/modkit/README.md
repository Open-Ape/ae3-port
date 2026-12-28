# modkit

The kit for makers of mods: eight commands that make, check, start and pack a mod. [docs/mods/README.md](../../docs/mods/README.md) is the guide for those who
use it, and [FORMATS.md](../../docs/mods/FORMATS.md) describes the files. This page is for people who work on the kit itself.

It is not used from here. `python build.py` puts it together as `build/ae3-modkit`, with the header files of the decompilation and with what the build of the game
knows about the three versions. If the compiled games are there, this does the same without a build:

    python tools/make_modkit.py --image build/ae3-port/image --decomp build/game/decomp-<eight digits of the commit> --out build/ae3-modkit

[make_modkit.py](../make_modkit.py) says what is in it, and `tools/release.py` makes `ae3-modkit-<version>.zip` of it. The kit needs nothing of this repository, works in
any folder, and has nothing in it that comes from a disc.

## Tests

    cd tools
    python -m unittest discover -s modkit/tests -t .

They need clang 23 and no game: `tests/made_up.py` has a small one with three versions, their discs, and a program in place of the port. With a finished kit in
`build/ae3-modkit`, or where `AE3_MODKIT` says, `test_finished_kit.py` tries that one too: every header file in it, a mod of each kind, and each example in the guide.

## How it works

| Module | |
|---|---|
| `__main__.py`, `commands.py` | the command line: what each command takes, and in which order it does its work |
| `kit.py` | where the kit has its things, the mod that a maker means, what is remembered in `modkit.ini` |
| `making.py` | `new` |
| `looking.py` | `find` |
| `building.py` | `build`: every source for each version of the game, and one object if all three are the same |
| `usual.py`, `../gamebuild/alone.py` | the two forms of a source: plain code for this PC, and code that is made as the game itself is |
| `../gamebuild/agree.py` | what a source believes about the game, compared with what the build of the game knows, and what two sources of a mod take at once |
| `said.py` | the messages of clang in the words of the kit |
| `slips.py` | the commonest slips in C, and what to say about them |
| `checking.py`, `port.py` | `check` and `try`: where the port and the discs are, what the port says about a mod, and what its log says |
| `packing.py` | `zip` |
| `unpacking.py`, `disc.py` | `unpack`, and reading an image |
| `include/ae3_mod.h` | the interface for program code. `closed.txt`: functions that no mod can change |
| `file-example/`, `what-scripts-say/` | the example of `new --kind file`, and the mod that shows what scripts print. The other examples are in [`mods/`](../../mods) |

- **The port decides whether a mod fits.** `check`, `try` and `zip` ask it with `--check-mods` and print its sentences. No rule of FORMATS.md stands here a second
  time. The kit adds only what the port cannot know: what the compiler says, and which files of a mod are those of a disc.
- **A message says where, what is wrong, and what to do.** The tests have every one of them in full.
- **What it knows of the game** comes from `facts.json.xz` ([gamebuild](../gamebuild/README.md)), from the header files and lists of names of the decompilation, and from the
  maker's own disc. Numbers, texts and files are read from the disc when a command needs them, and nothing of them stays in the kit.
- **Whoever changes the interface for program code** changes `ae3_mod.h`, `MOMENTS` in `agree.py`, the port (`runtime/mods/object.cpp`, `services.cpp`,
  `game/mods/moments.c`) and FORMATS.md together. The compiler's options in `usual.py` are those of `made_up_mods` in `runtime/CMakeLists.txt`, and a test compares the two.
