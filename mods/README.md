# Mods for Ape Escape 3

Open *Mods* in the launcher or press F1 during play. All three bundled mods start disabled.
Save before restarting the game to apply your changes.

| Mod | Controls and gameplay | Saves |
|---|---|---|
| [New Game Plus](new-game-plus/README.txt) | Adds a second story with up to 24 extra monkeys. Survival is available immediately. | Both stories share six slots in the active folder. Pick a free one to keep your original story. |
| [Modern camera](camera-stick/) | By default, the right stick moves the camera, R1 jumps and R2 uses your gadget. | With normal saves, Time Attack displays new records without saving them. |
| [Cheats](cheats/) | Options include no damage, endless lives and all gadgets. | Requires separate saves even with every option off. |

All active mods share one save folder. If any requires separate saves or has **Keep saves apart** on,
the game uses `cards with mods` by default. To return to regular saves, turn off mods that require
separate saves, clear **Keep saves apart** in Open-Ape for any mods you leave on and restart the game.

On the American disc, enabling New Game Plus replaces *Start* with *New Game* and *New Game Plus*.
Choose *New Game* to play the original story.

The four rooms in *Lost places* require the Japanese disc. If you play the American or European version,
select your Japanese ISO next to New Game Plus in the launcher. The [room guide](new-game-plus/README.txt)
covers the pirate harbor, fishing village, vent tunnel and twins' room.

## Mod kit examples

The [modding guide](../docs/mods/README.md) walks through [replacing the hand cursor](arrow-cursor/),
[adjusting jump height](higher-jumps/) and [changing the value of chips](more-chips/).
The kit includes these examples and the source for all three bundled mods. Only the bundled mods ship with the game.

## Adding one

- Add its id to `PLAYER_MODS` in [make_modkit.py](../tools/make_modkit.py) in the order you want for a new player. For an example, use `EXAMPLES` instead.
- Everything in it is our own work. No file, picture, sound or text of the game is in here, also not a changed one.
- The folder has the `id` as its name, a `README.txt` for people, and its source in `source/`. What is built from that is not kept here: `python build.py` makes it with
  the kit, as anybody else would, and puts the finished mods into `build/ae3-port/mods`.
- It runs with each of the three discs. [release.py](../tools/release.py) asks the port about each mod with all three, and makes no release if one does not fit.
- An idea that comes from somebody else is credited in [CREDITS.md](../CREDITS.md).
