<p align="center"><img src="docs/images/open-ape-logo.png" alt="Open-Ape" width="160"></p>

<h1 align="center">Ape Escape 3 PC Port (ae3-port)</h1>

<p align="center">
<a href="https://github.com/Open-Ape/open-ape/releases"><img src="https://img.shields.io/github/v/release/Open-Ape/open-ape?include_prereleases&label=Download%20the%20launcher&color=2ea44f" alt="Download the launcher"></a>
<a href="https://github.com/Open-Ape/ae3-port/releases"><img src="https://img.shields.io/github/v/release/Open-Ape/ae3-port?include_prereleases&label=port" alt="Newest version of the port"></a>
<a href="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml"><img src="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml/badge.svg" alt="Build and test"></a>
<a href="https://github.com/Open-Ape/ae3-port/actions/workflows/port.yml"><img src="https://github.com/Open-Ape/ae3-port/actions/workflows/port.yml/badge.svg" alt="Whole port"></a>
<a href="https://discord.gg/NeUzz78wzC"><img src="https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white" alt="Discord"></a>
</p>

> **To play the game, get the [Open-Ape launcher](https://github.com/Open-Ape/open-ape/releases).** It looks at the image of your own disc, gets the
> port from here and starts it. This repository is for people who want to read the source, build it or help.

A native PC port of **Ape Escape 3** (PlayStation 2, 2005), in development. Part of
[Open-Ape](https://github.com/Open-Ape).

The port runs the game's own code: the C and C++ source recovered by the matching decompilation
[ae3-decomp](https://github.com/Open-Ape/ae3-decomp), compiled for 64-bit Windows, with a renderer of its own. It does not
imitate the console's processor, and it needs no BIOS. Two projects have shown that this way works:
[OpenGOAL](https://github.com/open-goal/jak-project) and [OpenRAC](https://github.com/OpenRAC/OpenRAC).

It is an early test version. A player has finished it on a PC of their own: from a new game through both ends, with every
monkey of the stages, in a good six hours, and the game never stopped. Another one has finished the story as Kei, also without a
stop. Version 0.1.2 was made for PCs without a separate graphics card. What
has been tried and what has not is [written down openly](#tried-and-not-tried-yet). It needs Windows 11, or Windows 10 from version 1909 on, a graphics card with
Direct3D 11, and the image of your own disc, an `.iso` file. No game file is part of this repository or of a download, and none may be added.

**One disc is enough, and it can be the American (SCUS-97501), the European (SCES-53642) or the Japanese one (SCPS-15096).** This is new in version 0.1.3.
[The three versions](docs/regional-content.md) says how they differ, and what the American game can take from another
disc if you own that as well.

## State

The port is in stage 4 of 6 (27 December 2026).

| Stage | What works then | |
|---|---|---|
| 1. Test board | The recovered functions give the same result on the PC as the original code, function by function | Done. Of 10,417 recorded calls 9,400 give the same result and 942 could be compared only in part; 53 differ, 22 cannot run alone. The original code ran in [reape3](https://github.com/Open-Ape/reape3) for this, not on a console, so both sides used the arithmetic of a PC. The port itself uses that of the console |
| 2. Title screen | The game starts from your disc image and reaches its main menu | Done |
| 3. Walking around | Tutorial and hub, playable, with sound | Done |
| **4. The whole game** | Every stage, boss, vehicle and mini-game, with movies and saves | **Now.** All stages and bosses are played to their end; most of the mini games are not |
| 5. Finished for one version | The American version, played to its end by several people on several PCs, started from the launcher | |
| 6. The other versions | European and Japanese, played to their end by people too | Begun: both run, a script has played each from a new game through both ends, and a person has played both for three quarters of an hour in all |

### Tried, and not tried yet

We know of five people who have played the port. The first two, on Windows 11 and with a DualSense:

- **As Yumi, the whole game.** From a new game through both ends, with every monkey of the stages, those of the second round and the eight secret ones: 6 hours and
  15 minutes in nine starts, on a PC with a Ryzen 7 9800X3D and a GeForce RTX 5070 Ti. The first round was played with 0.1.0; the end of the second round, the last
  fight and the second end with 0.1.1. This is from the player's own report, made from the logs of the port.
- **As Kei, the story to its end.** From a new game through the first end: almost two hours with 0.1.0, one hour with 0.1.1 and 81 minutes with 0.1.2, on a PC with a
  GeForce RTX 4090. A script has repeated all three sessions button by button, and each ended with the same saves.
- **The European and the Japanese version, three quarters of an hour in all.** The person who played as Kei has tried both with 0.1.3, each with its own disc. Mostly they went on
  from finished saves that the script had made: Tomoki City and Bootown to their ends in the Japanese version, Tomoki City to its end, the shops and a part of Airplane Squadron
  in the European one. There they have also begun a new game, finished Seaside Resort and saved.

The game did not stop in any of these sessions, and it kept the speed of the console. Two more have PCs without a separate graphics card:

- **On the graphics of a Core i5 of the 10th generation** 0.1.1 could be played, with a PS4 controller over Bluetooth, but sound and picture stuttered in cutscenes and menus.
- **On Intel HD Graphics 620** 0.1.1 was far too slow.

0.1.2 was made for PCs like these. Its compiled game is the one of 0.1.1, byte for byte; the program around it waits and works less. A script has repeated the first two sessions as Kei with it, three
hours in all, and they ended with the same saves. It has also played parts of them on two more PCs with Intel's built-in graphics, a Core i7 of the 11th generation and a Core Ultra 5, at the
resolution of the console. Both kept the speed of the console, without a gap in the sound; in the first eight minutes 49 and 92 of about 28,600 pictures never reached the screen.
How it runs on the two PCs above we have not heard yet. The fifth person has added the Nintendo Switch 2 Pro Controller, and has tried it in the game.

This is the short form. [docs/TESTED.md](docs/TESTED.md) has the whole list.

- *By a person* means played with a controller, about twelve hours in all so far. It does not mean that every corner of a level was seen.
- *Only by a script* means that a program pressed random buttons and helped itself where a person needs skill. That shows
  that a level starts, keeps running and leads on to the next one, and nothing more.

| | |
|---|---|
| **By a person** | The whole story as Yumi, through both ends, with the second round of the stages and all their monkeys. The story as Kei through the first end. Going on after a game over. All gadgets, all seven costumes, the car, the robot, the boat and the tank. The hub with Monkey Mart, the gallery, the Monkepedia, the fortune teller, the mini game Super Monkey Throw Stadium and one training room; story movies; saving and loading; full screen and widescreen; a DualSense controller, and a PS4 controller over Bluetooth. Three quarters of an hour of the European and the Japanese version, with one time attack and the first stage of a new game |
| **Only by a script** | The European and the Japanese version, each from a new game through both ends; the last fight as Kei; buying in the other shops, the other training rooms, the film studio, the other mini games, survival, two controllers, a memory card that goes away during the game; Linux with Proton 10 and 11, in a virtual PC without a graphics card |
| **Known not to work** | Small things in the picture: some flat pictures lie up to one point of the game's own picture too far to the left or too high, the rain in one part of Bootown has hard edges, and the picture behind some menus is less sharp than the rest. |
| **Not tried yet** | The European and the Japanese version from a new game by a person; two people at one PC, a mini game won on purpose, the vibration of a DualSense and a PS4 controller, other controllers than these two and the Switch 2 Pro Controller, AMD cards, Windows 10, the port's own menu and questions with a real controller, a real PC with Linux or a Steam Deck, and 0.1.2 on a PC as weak as the one with HD Graphics 620 |

[New in 0.1.3](docs/releases/v0.1.3.md): the European and the Japanese disc, voices and monkeys of other versions for the American game, four
small corrections of the game that you can switch on, and the Nintendo Switch 2 Pro Controller, by USB. [getchuman](https://github.com/getchuman) has added that one and tried it with a real one on
Windows 11.

**Version 0.1.4** starts at 60 pictures a second with all three discs, even with a settings file from 0.1.3. For the old timing, press F1, choose *Picture* and set
*Frames per second* to *As on the PS2*. The change takes effect at the next start. The [player's guide](docs/README-for-players.txt) explains how to move your saves and mods to a new folder.

[Three mods come with the port](docs/releases/v0.1.4.md), all off at first.
*New Game Plus* adds a second story to the main menu and opens Survival from the start. On the American disc, turning it on replaces
*Start* with *New Game* for the original story and *New Game Plus* for the second one.
*Modern camera* lets you look around with the right stick. *Cheats* gives you options like endless lives and uses separate saves.
[The guide for makers](docs/mods/README.md) begins with a picture, which needs no compiler, and ends with a function of the game.

In the first two sessions with earlier builds the game stopped, once at the fortune teller and once at an extra life. Both causes are
repaired, and both sessions were repeated to their end afterwards. In the more than ten hours that were played since then it has not
stopped.

Both players saw the sky of Toytown turn into blocks of color in 0.1.0 when they looked up from the purple steps. The cause is a
[mistake in the data of the original game](docs/original-mistakes.md). It is repaired since 0.1.1, and the player who had reported it has
looked again: the sky is right now.

There are no dates. When something in this list changes, the list changes.

## What is here

| | |
|---|---|
| [docs/BUILDING.md](docs/BUILDING.md) | How to build everything, on one page |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | How the port works and how its parts fit together. Start here if you want to read the source |
| [docs/calling-convention.md](docs/calling-convention.md) | How the compiled functions call each other, and how that was found out |
| [docs/regional-content.md](docs/regional-content.md) | The American, the European and the Japanese version, and what the American one can take from another disc |
| [docs/original-mistakes.md](docs/original-mistakes.md) | Mistakes of the original game that were found while its code was recovered |
| [docs/mods/README.md](docs/mods/README.md) | How to make a mod, step by step. [FORMATS.md](docs/mods/FORMATS.md) beside it describes every file of one |
| [`mods/`](mods/README.md) | The port's own mods |
| [`tools/modkit/`](tools/modkit/README.md) | The kit with which mods are made, a download of its own: it finds things in the game, builds, checks, starts and packs |
| [`tools/gamebuild/`](tools/gamebuild/README.md) | Compiles the 21,000 sources of ae3-decomp for the PC, to one file for each of the three versions. No file of the game is needed for it |
| [`game/`](game/README.md) | What the game's code needs on a PC: the PS2 instructions as C++ functions, the programs of the vector units, corrections |
| [`runtime/`](runtime/README.md) | `ae3-port.exe`: loads the game and stands in for the console around it: kernel, hardware registers, time |
| [`services/`](services/README.md) | What the console's second processor does for the game: disc, archive, controllers, memory cards |
| [`sound/`](sound/README.md) | The game's sound driver and the sound chip |
| [`ipu/`](ipu/README.md) | The chip that decodes the movies |
| [`renderer/`](renderer/README.md) | From the game's drawing lists to the picture, with Direct3D 11, or exactly in software; the window |
| [`platform/`](platform/README.md) | Controllers, sound device and settings of the PC |
| [`testboard/`](testboard/README.md) | Compares the compiled functions one by one with recordings of the original |
| [`host/`](host/README.md) | First versions of the disc reader and other services, with their tests. The program has its own now |
| [`common/`](common/oddities.h) | One header for all parts: what a player's game goes on after, and where a test ends |
| [`tools/release.py`](tools/release.py) | Makes a download out of the program and the compiled game, and refuses if anything in it is on one of the three discs as well |

The launcher is a project of its own, because it is meant for every Ape Escape game that gets a port:
[open-ape](https://github.com/Open-Ape/open-ape).

## Build it yourself

With Git, Python, LLVM and Visual Studio's C++ tools installed ([BUILDING.md](docs/BUILDING.md) has the commands for these too):

```powershell
git clone https://github.com/Open-Ape/ae3-port.git
cd ae3-port
python build.py
```

GitHub builds and tests every part at each change, and compiles the game from the public decompilation. Everybody can compare that with the files of a
download.

The [releases](https://github.com/Open-Ape/ae3-port/releases) hold the files that the launcher gets. The archive also runs without it; `README.txt` in it says how.

## Taking part

Questions, ideas and help are welcome on [Discord](https://discord.gg/NeUzz78wzC). The most useful things at the moment are reports from other PCs, and readable names
and types in [ae3-decomp](https://github.com/Open-Ape/ae3-decomp): each one ends up here too. [CONTRIBUTING.md](CONTRIBUTING.md) says how the work is done, and
[LEGAL.md](LEGAL.md) what must never be sent. If you would like the game to be different, [make a mod](docs/mods/README.md).

If the game stops, a window names the folder with the log. Attach that folder to a [report](https://github.com/Open-Ape/ae3-port/issues), with a sentence about what you did. The port itself
sends nothing anywhere.

## License

GNU General Public License v3.0 ([LICENSE](LICENSE)). Parts from other projects keep their own licenses, see
[CREDITS.md](CREDITS.md).

ae3-port is an unofficial fan project. It is not affiliated with or endorsed by Sony Interactive Entertainment. Ape Escape
and PlayStation are its trademarks, used here only to identify the game and the console.
