# Contributing

Help is welcome. Say on [Discord](https://discord.gg/NeUzz78wzC) or in an [issue](https://github.com/Open-Ape/ae3-port/issues) what you want to work on before you start with
something large, so that nobody does the same thing twice. Read [LEGAL.md](LEGAL.md) before you send anything.

## What helps most

1. **Reports.** The European and the Japanese version were played by hand for only half an hour in all so far, so every hour with one of them helps. We know of five PCs on which the port was played so far. That it works on yours is worth a line, too: processor, graphics card, version of Windows, controller, how far you came. If it stopped,
   attach the folder that the message names; with it the same moment can be played again.
2. **The decompilation.** Readable names and types in [ae3-decomp](https://github.com/Open-Ape/ae3-decomp) end up here with the next commit in `decomp.lock`.
3. **What the list says.** [Known not to work, and not tried yet](README.md#tried-and-not-tried-yet).
4. **What the console really does.** Places that are not certain are named at the end of the README of each part. Results from a real PlayStation 2 settle them.

## Where a correction belongs

| What is wrong | Where |
|---|---|
| The game's code does something else than the original, or passes too few arguments | In [ae3-decomp](https://github.com/Open-Ape/ae3-decomp), if all versions still match there; otherwise in `game/fixes/sources.txt`, with the reason. It counts for all three versions of the game, so compile all three |
| The compiler for the PC reads a source in another way than the old one | A rule in `tools/gamebuild/`, with a test |
| Something around the game: picture, sound, disc, controllers, time | The part with that name |
| The original does it as well | `docs/original-mistakes.md`. The port keeps it |

What should be another game than the original is a mod and not a correction. [Anybody can make one](docs/mods/README.md), without changing anything here.

## Rules

- **No guessing.** What is not known is called unknown, in the code too, and stops with a message instead of inventing a result.
- **Every correction comes with a test** that fails without it, wherever that is possible. Tests need no file of the game: they bring small programs, archives and lists of their own.
- **Nothing the game sees may depend on the speed of the PC.** The same buttons, date and memory cards give the same run, to the cycle. Checks and reports rely on that.
- **Code of others** only with its license and a line in [CREDITS.md](CREDITS.md). Ideas of others get a line there, too.
- Comments say why, in plain English. Names say what. Each part has a README that says what it promises to the others; change it with the code.
- C++20 in the parts, C++17 in `game/`, Python without packages from outside in the build. No warnings: they are errors here.

## Before you send a pull request

```powershell
python build.py --test
```

and the tests of the part that you have changed ([BUILDING.md](docs/BUILDING.md), "The parts on their own"). GitHub runs all of them again. A change of `tools/gamebuild/`, `game/` or `decomp.lock` also has to
go through the checks in [tools/gamebuild/README.md](tools/gamebuild/README.md), "Is it right?", as far as you can: some need the game's executable or recordings. Say
which ones you could not run.

What you send is published under the [license](LICENSE) of this repository, GPL-3.0.
