<p align="center"><img src="docs/images/open-ape-logo.png" alt="Open-Ape" width="160"></p>

<h1 align="center">ae3-port</h1>

<p align="center">
<a href="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml"><img src="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml/badge.svg" alt="Build and test"></a>
<a href="https://discord.gg/NeUzz78wzC"><img src="https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white" alt="Discord"></a>
</p>

A native PC port of **Ape Escape 3** (PlayStation 2, 2005), in early development. Part of
[Open-Ape](https://github.com/Open-Ape).

> **There is nothing to play yet, and no download.** This repository is public so that everybody can follow and join the
> work. You will need your own copy of the game; no game file is part of this repository, and none may be added.

The port runs the game's own code: the C and C++ source recovered by the matching decompilation
[ae3-decomp](https://github.com/Open-Ape/ae3-decomp), compiled for 64-bit Windows, with a renderer of its own. It does not
imitate the console's processor, and it needs no BIOS. Two projects have shown that this way works:
[OpenGOAL](https://github.com/open-goal/jak-project) and [OpenRAC](https://github.com/OpenRAC/OpenRAC).

## State

Stage 1 of 6 has begun.

| Stage | What works then |
|---|---|
| **1. Test board** (now) | The recovered functions give the same result on the PC as the original code on the console, function by function. The renderer draws two recorded pictures |
| 2. Title screen | The game starts from your disc image and reaches its main menu |
| 3. Walking around | Tutorial and hub, playable, with sound |
| 4. The whole game | Every stage, boss, vehicle and mini-game, with movies and saves |
| 5. First release | The American version for Windows, started from the [Open-Ape launcher](https://github.com/Open-Ape/open-ape) |
| 6. The other versions | European and Japanese |

There are no dates. They would be guesses until stage 1 has given numbers.

## What is here

| | |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | How the port works and how its parts fit together. Start here |
| [docs/original-mistakes.md](docs/original-mistakes.md) | Mistakes of the original game that were found while its code was recovered |
| [`host/`](host/README.md) | Portable services: disc and archive reading, memory card, pad, timing. Builds and is tested on its own |
| [`game/ee/`](game/ee/README.md) | The PS2 instructions that C cannot express, as C++ functions. They reproduce all 2,491 results that were recorded on real consoles for them |
| [`game/vu/`](game/vu/README.md) | The four programs that the game loads into the PS2's vector units, as C++: its whole model renderer, particles, movie colors and matrix maths. The page explains how a model is stored and drawn |
| `tools/gamebuild/`, `runtime/`, `renderer/`, `testboard/` | In work, see the architecture |

The launcher is a project of its own, because it is meant for every Ape Escape game that gets a port:
[open-ape](https://github.com/Open-Ape/open-ape).

## Build what is there

```powershell
git clone https://github.com/Open-Ape/ae3-port.git
cd ae3-port
cmake -S host -B build/host -A x64
cmake --build build/host --config Release
ctest --test-dir build/host -C Release --output-on-failure
```

You need Visual Studio 2022 or newer with C++, CMake 3.20 or newer and Python 3.9 or newer.

## Taking part

Questions, ideas and help are welcome on [Discord](https://discord.gg/NeUzz78wzC). For the port, the most useful things at
the moment are readable names and types in [ae3-decomp](https://github.com/Open-Ape/ae3-decomp): each one ends up here too.
Read [LEGAL.md](LEGAL.md) before you send anything.

## License

GNU General Public License v3.0 ([LICENSE](LICENSE)). Parts from other projects keep their own licenses, see
[CREDITS.md](CREDITS.md).

ae3-port is an unofficial fan project. It is not affiliated with or endorsed by Sony Interactive Entertainment. Ape Escape
and PlayStation are its trademarks, used here only to identify the game and the console.
