<p align="center"><img src="docs/images/open-ape-logo.png" alt="Open-Ape" width="160"></p>

<h1 align="center">ae3-port</h1>

<p align="center">
<a href="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml"><img src="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml/badge.svg" alt="Build and test"></a>
<a href="https://discord.gg/NeUzz78wzC"><img src="https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white" alt="Discord"></a>
</p>

A native PC port of **Ape Escape 3** (PlayStation 2, 2005), in development. Part of
[Open-Ape](https://github.com/Open-Ape).

> **There is no download yet.** The game is playable in large parts, but only on the PC where the port is made. What has
> been tried and what has not is [written down openly](#tried-and-not-tried-yet). The source of the parts that make it run
> is not here yet; it follows as soon as it has been checked. You will need your own copy of the game; no game file is part
> of this repository, and none may be added.

The port runs the game's own code: the C and C++ source recovered by the matching decompilation
[ae3-decomp](https://github.com/Open-Ape/ae3-decomp), compiled for 64-bit Windows, with a renderer of its own. It does not
imitate the console's processor, and it needs no BIOS. Two projects have shown that this way works:
[OpenGOAL](https://github.com/open-goal/jak-project) and [OpenRAC](https://github.com/OpenRAC/OpenRAC).

## State

The port is in stage 4 of 6 (23 December 2026, test version 19).

| Stage | What works then | |
|---|---|---|
| 1. Test board | The recovered functions give the same result on the PC as the original code on the console, function by function | Done. Of 10,417 recorded calls 9,397 give the same result and 948 could be compared only in part; 52 differ, 20 cannot run alone |
| 2. Title screen | The game starts from your disc image and reaches its main menu | Done |
| 3. Walking around | Tutorial and hub, playable, with sound | Done |
| **4. The whole game** | Every stage, boss, vehicle and mini-game, with movies and saves | **Now** |
| 5. First release | The American version for Windows, started from the [Open-Ape launcher](https://github.com/Open-Ape/open-ape) | |
| 6. The other versions | European and Japanese | |

### Tried, and not tried yet

All of this was tried with the American version of the game on one PC (Windows 11, GeForce RTX 4090).

- *By a person* means played with a controller, about an hour in all so far. It does not mean that every corner of a level
  was seen.
- *Only by a script* means that a program pressed random buttons for a while. That shows that a level starts and keeps
  running, and nothing more.

| | |
|---|---|
| **By a person** | The TV station at the start, Seaside Resort, Hide-n-Seek Forest, Saru-mon's Castle, the fight against Monkey White, Bootown, The Emperor's Castle, the fight against Monkey Yellow, Mount Amazing, Toytown, Arctic Wonderland. The hub with its shops, the gallery and one training room; story movies; saving and loading; a DualSense controller |
| **Only by a script** | The Big City, Specter TV Studio, Wild West Town, the fight against Monkey Blue, The Hot Springs, Winterville, and everything after Arctic Wonderland; the fortune teller, the Monkepedia, the other training rooms |
| **Known not to work** | A part of the fifth boss fight stops when a test enters it directly. One page of the Monkepedia has a black middle. If the disc image lies on a hard disk that has gone to sleep, the game can stop |
| **Not tried yet** | *Continue* after a game over, the mini games, two players, a movie of your own in the cinema mode, the end of the story and what comes after it, the vibration of the controller, any other PC, graphics card or version of Windows |

In that hour the game stopped twice, at the fortune teller and at an extra life. Both causes are repaired, and both
sessions were repeated to their end afterwards.

There are no dates. When something in this list changes, the list changes.

## What is here

| | |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | How the port works and how its parts fit together. Start here |
| [docs/original-mistakes.md](docs/original-mistakes.md) | Mistakes of the original game that were found while its code was recovered |
| [`host/`](host/README.md) | Portable services: disc and archive reading, memory card, pad, timing. Builds and is tested on its own |
| [`game/ee/`](game/ee/README.md) | The PS2 instructions that C cannot express, as C++ functions. They reproduce all 2,491 results that were recorded on real consoles for them |
| [`game/vu/`](game/vu/README.md) | The four programs that the game loads into the PS2's vector units, as C++: its whole model renderer, particles, movie colors and matrix maths. The page explains how a model is stored and drawn |
| *Not here yet* | The tool that compiles the game for the PC, the runtime, the renderer, sound, controllers and the test board. They work in the test version and follow after their check. The architecture describes them |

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
