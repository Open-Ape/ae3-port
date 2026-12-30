# Building the port

From an empty PC with Windows 11, or Windows 10 from version 1909 on, to the finished port. No file of the game is needed for it. Only for
playing you need the image of your own disc: the American (SCUS-97501), the European (SCES-53642) or the Japanese version (SCPS-15096).

## 1. Tools

Skip what you have already. In PowerShell:

```powershell
winget install Git.Git
winget install Python.Python.3.14
winget install LLVM.LLVM --version 23.1.5
winget install Microsoft.VisualStudio.BuildTools --override "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

- **Python** 3.12 or newer. Nothing from outside its standard library is needed.
- **LLVM 23** is required for a full build. Some bundled mods use `AE3_EXACT`, which requires this major version.
  Use **23.1.5** to match the compiler used for the [downloads](https://github.com/Open-Ape/ae3-port/releases).
- **Visual Studio** brings the libraries for Windows, the Windows SDK, CMake and Ninja. An installed Visual Studio with "Desktop development with C++" does as well. Tried with
  version 2026, not with 2022.

Open a new PowerShell window afterwards, so that it finds the new programs. If `python` opens the Microsoft Store there, write `py` instead.

## 2. Build

```powershell
git clone https://github.com/Open-Ape/ae3-port.git
cd ae3-port
python build.py
```

In a folder with letters that the language of your Windows does not have, the port builds and runs, but its tests do not find their files.

The build loads two things from GitHub: the sources of the decompilation, and those of zlib 1.3.2, whose check sum it compares.

The game is compiled once for the disc of each region. If you want it only for your own disc, name that one, for example `python build.py --disc SCES_536.42` for the European one; the other two are
`SCUS_975.01` (American) and `SCPS_150.96` (Japanese).

The program takes about a minute, the game for all three discs about half an hour: with six compilers at a time (`--jobs 6`) 17 minutes for the first disc, and four to six for each of the other
two, because most of it is the same. A second time only what has changed is built. Everything lies in `build/` and needs about 1.5 GB; `build/game/` holds more than 200,000 small files and
can be deleted afterwards. The result is `build/ae3-port/`:

| | |
|---|---|
| `ae3-port.exe` | The program, from this repository |
| `ae3-port-wine.exe` | The same program with another header, made by `tools/for_wine.py`. `ae3-port.exe` starts it by itself where Proton on Linux needs it |
| `image/SCUS_975.01/`, `image/SCES_536.42/`, `image/SCPS_150.96/` | The compiled game for each disc, `game.elf`, and its map, `game.json`, from the sources of [ae3-decomp](https://github.com/Open-Ape/ae3-decomp). Beside them lies what only mods need: `moments.o`, from [`game/mods`](../game/README.md), and `facts.json.xz`, with which the kit is made |
| `mods/` | The [bundled mods](../mods/README.md) start disabled on a fresh build. Rebuilding them preserves other mods and your `list.json`. |

The build needs `facts.json.xz` in all three regional image folders to make the [mod kit](mods/README.md)
in `build/ae3-modkit/` and the bundled mods. If any are missing, `build.py` skips both steps.

A fresh local build has no [release manifest](mods/FORMATS.md#1-where-everything-lies).
Even the bundled mods need [permission to run code](mods/FORMATS.md#5-sums). Only allow code you trust.
If you start the port with `--mod <folder>`, you grant that mod permission for that run.

## 3. Play

Start `ae3-port.exe`. The first time it asks for the image of your disc. It writes `ae3-port.ini` beside itself, with all settings and what they mean.
[runtime/README.md](../runtime/README.md) lists the options of the command line.

## The single steps

What `build.py` does, for those who want to change something or to go only a part of the way.

**The program.** In a "Developer PowerShell for VS", in the folder of the repository:

```powershell
$env:PATH = "C:\Program Files\LLVM\bin;$env:PATH"
cmake -S runtime -B build/runtime -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build/runtime
ctest --test-dir build/runtime --output-on-failure
```

Without a way to the internet, unpack [zlib 1.3.2](https://github.com/madler/zlib/releases/tag/v1.3.2) somewhere and add `-DFETCHCONTENT_SOURCE_DIR_ZLIB=<that folder>` to the first `cmake` line. This
works for `host` and `renderer` too.

**The compiled game.** `decomp.lock` names the commit of the decompilation that belongs to this state of the repository. Other commits need other corrections,
see [tools/gamebuild/README.md](../tools/gamebuild/README.md).

```powershell
git clone https://github.com/Open-Ape/ae3-decomp.git build/ae3-decomp
cd tools
python -m gamebuild.commit --repository ../build/ae3-decomp --commit (Get-Content ../decomp.lock | ConvertFrom-Json).commit --work ../build/game
cd ..
```

This is the game for the American disc, and the result is `build/game/image/`. With `--version SCES_536.42` or `--version SCPS_150.96` behind it, it is the one for the European or the Japanese disc,
in `build/game/image-SCES_536.42/` or `build/game/image-SCPS_150.96/`. What is the same for all of them is compiled only once.

The program looks for a folder `image` beside itself, or takes one with `--image`. It can hold a folder for each disc with the name of the program on it, as `build.py` makes them, or `game.elf`,
`game.json` and `moments.o` for one disc.

**The kit for makers of mods, and the port's own mods.** They need the games for all three discs in `build/game`, each made with the command above:

```powershell
python tools/make_modkit.py --image build/game --decomp (Get-Item build/game/decomp-*) --out build/ae3-modkit --mods build/ae3-port/mods
```

The kit builds the program code of these mods, so this shows at once whether it works. Without `--mods` it makes the kit alone. [tools/modkit/README.md](../tools/modkit/README.md) is about its insides.

**What can I compare?** For each disc, the [port workflow](../.github/workflows/port.yml) compares the Windows and Linux builds
of `game.elf`, `game.json` and `moments.o` byte for byte. It compares `facts.json.xz` after decompression because compression can vary.
This check does not cover the bundled mods or the whole kit.

The JSON file next to the Windows archive lists the SHA-256 of each file in that archive.
To compare the game images, run this command and look up the matching paths in the JSON file.

```powershell
Get-FileHash build/ae3-port/image/*/game.elf
```

The bytes of `ae3-port.exe` can vary with the build time and the version of Visual Studio.

## The parts on their own, and all tests

Every part builds alone and has tests that need no file of the game.

| Part | Where | Compiler |
|---|---|---|
| `host`, `ipu`, `sound`, `services`, `renderer` | Windows, Linux | any with C++20 |
| `platform` | Windows | any with C++20 |
| `runtime`, `testboard` | Windows | clang, as above |

```powershell
cmake -S renderer -B build/renderer -DCMAKE_BUILD_TYPE=Release
cmake --build build/renderer --config Release
ctest --test-dir build/renderer -C Release --output-on-failure
```

The rules of the game build, the kit for mods, and the scripts that make a release. The tests of a few checks for developers are left out if `rabbitizer` and `numpy` are not installed
(`pip install rabbitizer numpy`):

```powershell
cd tools
python -m unittest discover -s gamebuild/tests -t .
python -m unittest discover -s modkit/tests -t .
python -m unittest discover -s tests
```

The PS2 instructions against results that were recorded on real consoles, on Linux or in WSL, with g++ and clang:

```sh
git clone https://github.com/unknownbrackets/ps2autotests.git build/ps2autotests
bash game/ee/tests/run_tests.sh build/ps2autotests/tests
```

GitHub does all of this for every change, see [`build.yml`](../.github/workflows/build.yml).

What compares with the original needs files that are not here: recordings of the running game, the modules of its disc, or its executable. The README of each part says what was
compared and what came out.
