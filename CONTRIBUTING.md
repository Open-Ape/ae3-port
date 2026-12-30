# Contributing to ae3-port

If you're planning a large change, post an [issue](https://github.com/Open-Ape/ae3-port/issues) or ask on
[Discord](https://discord.gg/NeUzz78wzC) first so people can coordinate. Read [LEGAL.md](LEGAL.md)
before sharing files or code.

## Reporting a problem

Start with the port version, disc region, stage or menu, enabled mods and the steps that trigger the problem.
Describe what you expected and what happened. Include the exact error message if you saw one.

One bug made **Mute** switch back off if you held Right too long. To check the fix, open **F1 → Sound**.
Hold Right on **Volume** for half a second, then try the same on **Mute**. Volume should keep rising.
Mute should change just once. The [regression test](runtime/tests/menu_tests.cpp) is called `held_switches`.

For visual glitches, press **F9** to save a picture and mark the time in the log. Mention the camera angle
and whether the problem only appears in motion. For performance or input problems, include your CPU, GPU,
operating system and controller.

A text report is enough to start. The session folder can include personal paths, saves, screenshots and
controller inputs. Check any attachment before sharing it. Keep disc images, extracted game files, BIOS
files, other people's saves and memory captures private.

## What helps most

- [Playtest gaps](README.md#tried-and-not-tried-yet) include full European and Japanese playthroughs.
  Even a successful run helps if you tell us which version you played and how far you got.
- If you have a PS2, check an open question in a component's README. Give the disc region and the steps
  someone else can follow on the console.
- Function names and types belong in [ae3-decomp](https://github.com/Open-Ape/ae3-decomp).
  The port picks them up when [`decomp.lock`](decomp.lock) advances to a revision containing the change.

## Where a correction belongs

| What you found | Where to start |
|---|---|
| Recovered code behaves differently from the original, including a call with missing arguments | Fix it in [ae3-decomp](https://github.com/Open-Ape/ae3-decomp) if all three versions still match. Otherwise put the fix and its reason in [`game/fixes/sources.txt`](game/fixes/sources.txt). Compile all three versions. |
| The PC compiler interprets the source differently from the PS2 compiler | Add a rule and a test in [`tools/gamebuild/`](tools/gamebuild/README.md). |
| Rendering, sound, disc access, input or timing differs on PC | Find the responsible component in the [architecture guide](docs/ARCHITECTURE.md#2-parts). |
| The same bug occurs on PS2 | Record it in [original game issues](docs/original-mistakes.md). The port preserves that behavior by default. |

For a deliberate change to gameplay, [make a mod](docs/mods/README.md).

## Rules

- Mark unknown behavior explicitly. Stop with a message if the code would have to guess.
- Whenever possible, add a test that fails without the fix. Use small synthetic programs, archives or
  lists so the test can run without game files.
- Keep game timing independent of PC speed. Replays rely on identical inputs, date and memory cards
  producing the same run down to the cycle.
- Include the license for any third-party code and credit its author in [CREDITS.md](CREDITS.md).
  Credit borrowed ideas there too.
- Use descriptive names and explain decisions in plain English comments. Update the component's README
  if its behavior or interface changes.
- Use C++20 for port components, C++17 in `game/` and only the Python standard library for build scripts.
  The build treats warnings as errors.

## Before you send a pull request

Run the [tests for the component you changed](docs/BUILDING.md#the-parts-on-their-own-and-all-tests)
and this command from the repository root.

```powershell
python build.py --test
```

For changes to `tools/gamebuild/`, `game/` or `decomp.lock`, also follow the **Is it right?** checks in
[the game build guide](tools/gamebuild/README.md#a-new-commit-of-the-decompilation).
Some checks need a local executable or recordings. Say which checks you couldn't run.

Explain the cause in your own words and include the test results before and after the fix.
The same evidence helps reviewers check a patch written with AI assistance.

Contributions are published under this repository's [GPL-3.0 license](LICENSE).
