<p align="center"><img src="docs/images/open-ape-logo.png" alt="Open-Ape" width="160"></p>

<h1 align="center">Ape Escape 3 PC Port (ae3-port)</h1>

<p align="center">
<a href="https://github.com/Open-Ape/ae3-port/releases"><img src="https://img.shields.io/github/v/release/Open-Ape/ae3-port?include_prereleases&label=port" alt="Newest version of the port"></a>
<a href="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml"><img src="https://github.com/Open-Ape/ae3-port/actions/workflows/build.yml/badge.svg" alt="Build and test"></a>
<a href="https://github.com/Open-Ape/ae3-port/actions/workflows/port.yml"><img src="https://github.com/Open-Ape/ae3-port/actions/workflows/port.yml/badge.svg" alt="Whole port"></a>
<a href="https://discord.gg/NeUzz78wzC"><img src="https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white" alt="Discord"></a>
</p>

**Ape Escape 3** is a native Windows port of the PlayStation 2 game.

## How to play

Use an ISO of your own American (SCUS-97501), European (SCES-53642) or Japanese (SCPS-15096) disc. One image is enough. Keep it in place so the game can read it. No BIOS is required.

- **[Open-Ape](https://github.com/Open-Ape/open-ape/releases)** — Run `Open-Ape.exe`, select your ISO, choose **Get Ape Escape 3**, then **Play**.
- **[RecompLauncher](https://recomplauncher.com/game/ae3-port)** — Select your ISO on the game's setup page and choose **Play**.

## What's in it

- Play with a keyboard or controller. [getchuman](https://github.com/getchuman) added USB support for the Switch 2 Pro Controller.
- Press **F1** to pause and change controls, picture, volume or game speed, or choose a mod.
- Choose the original PS2 frame rate, 60 fps or a higher rate up to your screen's refresh rate.
- Adjust picture detail, drawing distance and ground smoothing.
- Choose **New Game Plus**, **Modern camera** or **Cheats**. All three start off. In v0.1.4, New Game Plus adds encounters and unlocks Survival; four restored rooms use data from a Japanese disc image.
- With the American and Japanese discs, choose Japanese films, the title screen, voices or dialogue. [rekkuson](https://github.com/rekkuson) added the film and title choices and expanded the voice and dialogue options.

You'll need 64-bit Windows 11 or Windows 10 version 1909 or later and a graphics card with Direct3D 11. On Linux, try the Windows build with Proton 10 or newer; see the testing notes below.

The player's guide is `README.txt` in the Windows archive. [View the source template](docs/README-for-players.txt).

[0.1.4 release notes](docs/releases/v0.1.4.md) · [Regional differences](docs/regional-content.md) · [Build from source](#build-it-yourself)

<a href="https://github.com/Open-Ape/open-ape/releases"><img src="https://img.shields.io/github/v/release/Open-Ape/open-ape?include_prereleases&label=Download%20Open-Ape&color=2ea44f" alt="Download Open-Ape"></a>

In Open-Ape 0.1.2, choose a second disc under **Settings → Regional content**. In RecompLauncher, close the game and edit `[game]` in `recompdata/ae3-port.ini`. Set `jp_disc` to your Japanese ISO path or `pal_disc` to your European ISO path. The file explains the regional choices.

## State

The port is in **stage 4 of 6** as of 30 December 2026. Players have finished the American story
with both characters. Those reports cover versions 0.1.0 through 0.1.2.
We still need complete runs on more PCs, especially with the European and Japanese discs.

All three regions default to the *60* setting. For the European game's original 50 Hz timing,
choose *Picture → Frames per second → As on the PS2* and restart.

To try [New Game Plus](mods/README.md), save your game, enable the mod under **F1 → Mods**,
then restart and select *New Game Plus* at the title screen. **Use a free save slot.**
Both stories share six slots in the active save folder. Four restored rooms require a Japanese
disc, even if you're playing in English. The [room guide](mods/new-game-plus/README.txt) explains
where to find them.

### Tried, and not tried yet

| Test | Result |
|---|---|
| American disc, players | One player reached both endings with Yumi and caught all 449 monkeys. Another reached the first ending with Kei. The [playtest log](docs/TESTED.md) lists their builds, hardware and times. |
| European and Japanese discs | One player tried individual stages on 0.1.3. Automated runs reached both endings in each region. The [stage scripts](tools/story/README.md) can move the player and change game state to get past obstacles. |
| New Game Plus, 0.1.4 | A player visited all four restored rooms. Assisted tests covered routes, catches and saves. We haven't finished the story with all three bundled mods enabled together. |
| Controllers | Players used a DualSense and a PS4 controller. [getchuman](https://github.com/getchuman) added and tested the Switch 2 Pro Controller over USB on Windows 11. The startup prompts have only been tested with simulated controllers. |
| Graphics | Some sprites can be off by one pixel, rain in part of Bootown has hard edges, and some menu backgrounds look soft. Integrated graphics results vary. See [hardware tests](docs/TESTED.md#integrated-graphics). |
| Linux | [One player](https://github.com/Open-Ape/ae3-port/issues/2) reported that 0.1.3 launched. Automated Proton runs used a virtual machine. We have no extended Steam Deck playthrough. Two RecompLauncher player reports rated v0.1.3 Plays Great through Proton: one on Bazzite and one on SteamOS (Steam Deck). These are not v0.1.4 results. |

Other gaps include Windows 10, AMD graphics, two people playing together and finishing the
minigames by hand. [Detailed results](docs/TESTED.md) distinguish controller play, input replays
and assisted tests.

## What is here

This repository builds the Windows port. [ae3-decomp](https://github.com/Open-Ape/ae3-decomp)
reconstructs the game's source and checks the compiled functions against PS2 code.
[`decomp.lock`](decomp.lock) pins the revision used here. We compile that source for Windows
and supply the rendering, sound, input and disc services the game expects.

Two players reported that the sky broke into blocks of color when they looked up from the
purple steps in Toytown. When the game drew a gold chip just before the sky,
the sky inherited an invalid texture setting from the chip. The [fix in 0.1.1](docs/original-mistakes.md)
uses the default setting in that case. The player who reported it checked the same spot again.

For a first look at the code, start with [the architecture](docs/ARCHITECTURE.md).

| Area | Source and notes |
|---|---|
| Compiling the game | [Game build](tools/gamebuild/README.md), [PS2 instructions and vector units](game/README.md), [calling convention](docs/calling-convention.md) |
| Running it | [Runtime](runtime/README.md), [disc and memory card services](services/README.md), [controllers and settings](platform/README.md) |
| Picture and sound | [Renderer](renderer/README.md), [movie decoder](ipu/README.md), [sound driver](sound/README.md) |
| Comparing behavior | [Function tests](testboard/README.md), [early service tests](host/README.md), [conditions the game can recover from](common/oddities.h) |
| Making mods | [Tutorial](docs/mods/README.md), [formats](docs/mods/FORMATS.md), [mod kit](tools/modkit/README.md) |
| Packaging | [Release checks](tools/release.py) compare downloads with disc contents and flag unexplained matches. |

The port draws on work by [OpenGOAL](https://github.com/open-goal/jak-project) and
[OpenRAC](https://github.com/OpenRAC/OpenRAC). See [credits](CREDITS.md) for specific contributions.

<details>
<summary>Development milestones and early function tests</summary>

1. Compare individual functions. Of 10,417 recorded calls, 9,400 agreed, 942 could only be compared
   in part, 53 differed and 22 couldn't run in isolation. The reference calls ran in
   [reape3](https://github.com/Open-Ape/reape3) on a PC. These are behavior comparisons.
   For PS2 byte matching, see [ae3-decomp](https://github.com/Open-Ape/ae3-decomp).
2. Start from a disc image and reach the title screen.
3. Play the tutorial and TV Station with sound.
4. **Current stage.** Check the story, bosses, vehicles, minigames, movies and saves.
5. Confirm American playthroughs from the launcher on several PCs.
6. Confirm full European and Japanese playthroughs with players.

</details>

## Build it yourself

See [BUILDING.md](docs/BUILDING.md) for the required versions of Git, Python, LLVM and the
Visual Studio C++ tools. With those installed, run the following in PowerShell.

```powershell
git clone https://github.com/Open-Ape/ae3-port.git
cd ae3-port
python build.py
```

If you prefer to run without the launcher, extract the [Windows archive](https://github.com/Open-Ape/ae3-port/releases)
and follow `README.txt` inside it.

## Taking part

For a [bug report](https://github.com/Open-Ape/ae3-port/issues), include your port version,
disc region, stage, enabled mods and the last thing you did. For a visual glitch, **press F9**
to mark the moment in the log and save a picture. If it only happens in motion, say so.

The steps and error message are enough for a first report. **Check attachments before sharing.**
The session folder can contain personal paths, controller inputs and saves.
Keep disc images, BIOS files and extracted assets private. See [LEGAL.md](LEGAL.md).

AI tools helped write code, tests and documentation for this release. For examples you can
inspect, see the [jacket tests](renderer/tests/jacket.cpp) and [menu tests](runtime/tests/menu_tests.cpp).
[CONTRIBUTING.md](CONTRIBUTING.md) describes how to reproduce a problem and check a fix.
You can also ask on [Discord](https://discord.gg/NeUzz78wzC).

## License

GNU General Public License v3.0 ([LICENSE](LICENSE)). Parts from other projects keep their own licenses, see
[CREDITS.md](CREDITS.md).

ae3-port is an unofficial fan project. It is not affiliated with or endorsed by Sony Interactive Entertainment. Ape Escape
and PlayStation are its trademarks, used here only to identify the game and the console.
