# The port's own mods

All mods are off by default. Choose *Mods* in the game or in Open-Ape to switch them on and change their settings. Changes apply at the next start.

| Mod | What it does |
|---|---|
| [New Game Plus](new-game-plus/) | Adds a second story to the main menu: the whole game with cut content restored and finished. New Game stays the original. |
| [Modern camera](camera-stick/) | Look around with the right stick. R1 jumps, R2 uses your gadget. |
| [Cheats](cheats/) | No damage, endless lives, all gadgets and more. Has its own saves. |

On the American disc, switching on New Game Plus replaces *Start* with *New Game* for the original story and *New Game Plus* for the second one.
Survival is open from the start with New Game Plus. One copy of the game is enough, American, European or Japanese.
Not included without the Japanese disc: Four cut rooms (pirate harbor, fishing village, vent tunnel, twins' room). Everything else works with the disc you have.

The kit for makers includes these three mods with their source and three small examples for [the guide](../docs/mods/README.md).
[An arrow in place of the hand](arrow-cursor/) changes a picture, [Higher jumps](higher-jumps/) changes a number and [Chips count more](more-chips/)
changes a function. These examples are only in the kit.

## Adding one

- Add its id to `PLAYER_MODS` in [make_modkit.py](../tools/make_modkit.py) in the order you want for a new player. For an example, use `EXAMPLES` instead.
- Everything in it is our own work. No file, picture, sound or text of the game is in here, also not a changed one.
- The folder has the `id` as its name, a `README.txt` for people, and its source in `source/`. What is built from that is not kept here: `python build.py` makes it with
  the kit, as anybody else would, and puts the finished mods into `build/ae3-port/mods`.
- It runs with each of the three discs. [release.py](../tools/release.py) asks the port about each mod with all three, and makes no release if one does not fit.
- An idea that comes from somebody else is credited in [CREDITS.md](../CREDITS.md).
