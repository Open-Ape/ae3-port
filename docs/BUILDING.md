# Building the port

From an empty PC with Windows 11, or Windows 10 from version 1909 on, to the finished port. No file of the game is needed for it. Only for
playing you need the image of your own disc, the American version (SCUS-97501).

## 1. Tools

Skip what you have already. In PowerShell:

```powershell
winget install Git.Git
winget install Python.Python.3.14
winget install LLVM.LLVM --version 23.1.5
winget install Microsoft.VisualStudio.BuildTools --override "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

- **Python** 3.12 or newer. Nothing from outside its standard library is needed.
- **LLVM** has the compiler, clang, and its linker. Another version from 22 on works too, but only 23.1.5 gives the same bytes as the
  [downloads](https://github.com/Open-Ape/ae3-port/releases).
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

The program takes about a minute, the game a quarter of an hour: 17 minutes with six compilers at a time (`--jobs 6`), 16 minutes on GitHub's machine with four processors. A second
time only what has changed is built. Everything lies in `build/` and needs about 1 GB; `build/game/` holds 128,000 small files and can be deleted afterwards. The result is
`build/ae3-port/`:

| | |
|---|---|
| `ae3-port.exe` | The program, from this repository |
| `image/game.elf`, `image/game.json` | The compiled game and its map, from the sources of [ae3-decomp](https://github.com/Open-Ape/ae3-decomp) |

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

**The compiled game.** `decomp.lock` names the commit of the decompilation that belongs to this state of the repository. Other commits need other corrections,
see [tools/gamebuild/README.md](../tools/gamebuild/README.md).

```powershell
git clone https://github.com/Open-Ape/ae3-decomp.git build/ae3-decomp
cd tools
python -m gamebuild.commit --repository ../build/ae3-decomp --commit (Get-Content ../decomp.lock | ConvertFrom-Json).commit --work ../build/game
cd ..
```

The result is `build/game/image/`. The program looks for a folder `image` beside itself, or takes one with `--image`.

**Is it the same as in a download?** The same sources with clang 23.1.5 give the same bytes, on Windows and on Linux. Each release has a `.json` file
beside the archive with the SHA-256 of every file in it. Compare:

```powershell
Get-FileHash build/ae3-port/image/game.elf
```

[GitHub makes the whole port too](https://github.com/Open-Ape/ae3-port/actions/workflows/port.yml), with the same command, and prints the same sum for the game. For `ae3-port.exe` this does not
hold: the time at which it was made stands in it, and its bytes depend on the version of Visual Studio.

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

The rules of the game build (the tests of two checks for developers are left out if `rabbitizer` is not installed: `pip install rabbitizer`):

```powershell
cd tools
python -m unittest discover -s gamebuild/tests -t .
```

The PS2 instructions against results that were recorded on real consoles, on Linux or in WSL, with g++ and clang:

```sh
git clone https://github.com/unknownbrackets/ps2autotests.git build/ps2autotests
bash game/ee/tests/run_tests.sh build/ps2autotests/tests
```

GitHub does all of this for every change, see [`build.yml`](../.github/workflows/build.yml).

What compares with the original needs files that are not here: recordings of the running game, the modules of its disc, or its executable. The README of each part says what was
compared and what came out.
