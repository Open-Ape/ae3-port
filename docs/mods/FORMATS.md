# The formats of mods

This page is for people who write tools for mods, and for makers who want to know exactly what the port accepts. It describes format 1, which begins with
ae3-port 0.1.4. [`examples/`](examples/README.md) has right and wrong files for each format, with what has to come of them. The tests of the port and of its
launcher run over that folder. The mods in it and on this page, and the numbers that they change, are made up.

**The one rule above all others:** a mod never stops the game from starting. Whatever is wrong with one, the mod is left out, the page of the launcher and the
log say why in one sentence, and the game starts.

1. [Where everything lies](#1-where-everything-lies)
2. [What all JSON files have in common](#2-what-all-json-files-have-in-common)
3. [mod.json](#3-modjson)
4. [list.json](#4-listjson)
5. [Sums](#5-sums)
6. [Files of the game](#6-files-of-the-game)
7. [Textures](#7-textures)
8. [values.json](#8-valuesjson)
9. [Program code](#9-program-code)
10. [start.txt](#10-starttxt)
11. [--check-mods](#11---check-mods)
12. [Settings and options](#12-settings-and-options)
13. [Lines of the log](#13-lines-of-the-log)
14. [Recorded buttons](#14-recorded-buttons)
15. [Saves](#15-saves)
16. [When two mods want the same thing](#16-when-two-mods-want-the-same-thing)

---

## 1. Where everything lies

```
<the player's folder>\                      the folder of ae3-port.ini
  ae3-port.ini                              its part [mods] says whether mods run, and where they are
  cards\                                    the normal saves
  cards with mods\                          the saves of mods that keep them apart
  cards before mods\2026-12-27 21-30-00\    copies of the normal saves
  mods\list.json                            what the player has chosen. The launcher and the game's menu both write it
  mods\start.txt                            how the last start with mods went. The port writes it, the launcher only reads it
  mods\sums.txt                             a help of the port that makes the next look at the mods faster. It can be deleted at any time
  mods\<id>\                                a mod, unpacked
  mods\.new\                                what the launcher is unpacking at the moment

<the folder of ae3-port.exe>\mods\<id>\     the mods that come with the port
```

A folder in `mods\` whose name begins with a dot is not a mod, and the port passes over it without a word.

A mod is a folder with the name of its id. Only `mod.json` has to be there:

| In the folder of a mod | |
|---|---|
| `mod.json` | what it is, and what the player can choose (section 3) |
| `picture.png` | for the page where its maker offers the mod, up to 512 x 512. The launcher does not show it yet |
| `files\` | files of the game (section 6) |
| `files.us\`, `files.eu\`, `files.jp\` | the same, only for this version of the game |
| `files.uk\`, `files.fr\`, `files.de\`, `files.es\`, `files.it\` | the same, only for this language of the European disc |
| `textures\` | pictures in place of textures (section 7) |
| `values.json` | numbers of the game (section 8) |
| `code\` | program code (section 9) |
| `data\` | files that only the mod's own code reads |
| `source\`, `README.txt`, `LICENSE.txt` | for people. The port does not look at them |
| `texts\`, `scripts\` | kept for later. A mod that has one of them needs a newer version of the port |

Capitals do not matter in these names. Anything else gives a line in the log and does no harm. A folder without a `mod.json` is no mod: the port says so and
does not look at what else is in it.

**To give a mod to others**, put it into a zip file. The launcher takes the `mod.json` nearest the top. If it finds two at the same shortest distance,
it asks you to add the mods one at a time. Only files in the folder of that `mod.json` are installed.

The launcher, the kit and the port check the file types below. The same rules apply when you unpack a mod by hand.
Capitals do not matter.

| A file that ends with | may lie in a mod |
|---|---|
| `.exe` `.dll` `.com` `.scr` `.sys` `.cpl` `.ocx` `.msi` `.msp` `.msix` `.pif` `.lnk` | nowhere |
| `.bat` `.cmd` `.ps1` `.psm1` `.psd1` `.vbs` `.vbe` `.js` `.jse` `.ws` `.wsf` `.wsh` `.hta` `.sct` `.scf` `.reg` `.url` `.appref-ms` | only in `source\` |

**Limits.** They are checked before any file but `mod.json` is opened. A mod has at most 20,000 files, 20,000 folders and 4 GB. Every path in it, counted from
its own folder and with `/` between the parts, has at most 200 characters, and the whole path from the drive on at most 259: many functions of Windows take no
more. Characters are counted as Windows counts them, so an emoji is two. No part of a path is empty, ends with a dot or a blank, holds a character that Windows
does not allow in names, or is a name that Windows keeps for devices, with or without something behind a dot: `con`, `prn`, `aux`, `nul`, `conin$`, `conout$`,
`com0` to `com9` and `lpt0` to `lpt9`, also with ¹, ² or ³ as their digit. There are no links in a mod, only its own folder can be one. No two paths differ only
in capitals.

**Mods that come with the port** lie beside the program. The port takes only those for its own of which `manifest.json` of the release lists files. If a listed file in their `code/` or
`scripts/` is missing or has another size or SHA-256, the mod is left out. A file there that is not listed is passed over, with a line in the log. Whatever else
lies there counts as if it were in the player's folder, so nobody runs its code without a question. If `manifest.json` cannot be read, none is the port's own.
If `manifest.json` is missing, the same permission rules apply to every mod, even when the player keeps settings in a separate folder.
For a local build, use `--mod` to test your own code or give permission in the settings. The player's choices stay in `list.json`.
If the player's folder has a mod with the same id as a bundled mod, the bundled one counts.

---

## 2. What all JSON files have in common

- UTF-8, at most 1 MB, at most 32 lists and objects inside of each other. The mark that some editors write at the start of a file is allowed.
- Comments (`// to the end of the line` and `/* ... */`) and a comma behind the last entry are allowed. A comment cannot stand between a name and its colon, and
  one that begins with `//` cannot have the line ends U+2028 and U+2029 of other alphabets in it.
- If an object has the same name twice, the last one counts.
- A text cannot have the character U+0000 in it, nor half of a pair of `\u`. A number can be as large as a decimal number with 64 bits (`double`), not larger,
  and not closer to 0 without being 0. A whole number can be written as `1.0` as well.
- For .NET: `JsonDocument` with the options `CommentHandling = Skip`, `AllowTrailingCommas = true` and `MaxDepth = 32` reads the same files; `JsonNode` fails at a
  name that stands there twice. Four things `JsonDocument` lets pass, and whoever reads with it has to look for them: bytes in a comment that are no UTF-8,
  U+0000 in a text, a number that is too large (it becomes infinite), and one that is too close to 0 (it becomes 0). Half of a pair of `\u`, and bytes in a
  text that are no UTF-8, fail only when somebody asks for the text. `GetDouble` reads every number, `GetInt32` fails with `1.0`.
- An entry that nobody knows is a line in the log and no mistake. So a file for a later version can be read as well, as long as its `format` stays.
- `format` is 1. If it is higher, only a newer version of the port can read the file.

---

## 3. mod.json

```json
{
  "format": 1,
  "id": "moon-jump",
  "name": "Moon jump",
  "version": "1.0.0",
  "author": "somebody",
  "about": "You jump higher and fall slower.",
  "page": "https://example.org/moon-jump",
  "game": "ape-escape-3",
  "discs": ["us", "eu", "jp"],
  "changes": "progress",
  "needs": [{ "id": "shared-menu", "from": "1.2.0" }],
  "not_with": ["low-gravity"],
  "settings": [
    { "key": "extra", "kind": "tick", "name": "A second jump in the air", "usual": false },
    { "key": "height", "kind": "choice", "name": "How high", "usual": "high",
      "choices": [["low", "A little"], ["high", "A lot"], ["moon", "Like on the moon"]] },
    { "key": "fall", "kind": "number", "name": "Falling", "from": 0.1, "to": 1.0, "step": 0.1, "usual": 0.5,
      "about": "1 is as in the original." }
  ],
  "from_disc": { "disc": "jp", "files": ["stage/asia_c", "stage/tomo_d"], "without": ["stage/asia_c/text.bin"], "what": "Two more places" },
  "words": {
    "de": { "name": "Mondsprung", "about": "Man springt höher und fällt langsamer.",
            "settings": { "height": { "name": "Wie hoch", "choices": { "moon": "Wie auf dem Mond" } } } }
  }
}
```

| Entry | Has to be there | What it is |
|---|---|---|
| `format` | yes | 1 |
| `id` | yes | 2 to 40 of `a-z 0-9 -`, a letter first, and no name of a device. Also the name of the folder. It never changes: the player's choices, his saves and other mods go by it |
| `name` | yes | for people, in one line, not empty |
| `version` | yes | three numbers of up to six digits with dots between them, and a suffix if wanted: `1.0.0`, `1.0.0-beta.2`. A suffix is 1 to 32 of `0-9 A-Z a-z . -`, with a letter or a digit at both ends. They are ordered as on [semver.org](https://semver.org): `1.0.0-beta.2` comes before `1.0.0` |
| `game` | yes | `ape-escape-3` |
| `author`, `about`, `page` | no | for the page of the launcher. `about` can have line breaks. `page` is shown whole and has to begin with `https://`, otherwise it is not shown |
| `discs` | no | the versions of the game that it is for: `us`, `eu`, `jp`, at least one of them. Without this entry all three |
| `changes` | no | what it does to the game, see below |
| `needs` | no | other mods without which it cannot run, at most 100, by `id`, and with `from`, written like `version`, the smallest version. It should stand higher in the list than those: the launcher and the Mods page put it there when you switch it on. Two mods can need each other |
| `not_with` | no | ids of mods with which it cannot run, at most 100. The lower one of the two is left out. Its own id can stand neither here nor in `needs` |
| `settings` | no | what the player can choose, at most 100, see below |
| `from_disc` | no | files that the port takes from the player's own Japanese disc, see below |
| `words` | no | the words for people once more in other languages, by the two letters of the language. They are for the launcher, which speaks English today and does not use them yet. What is missing there is shown as it stands above, and what has another form is passed over, with a line in the log |

`name` and `author`, and the names of settings, groups and choices, are one line. They have no control characters, no line ends of other alphabets (U+2028,
U+2029), and no characters that turn the direction of writing (U+202A to U+202E, U+2066 to U+2069): a question about a mod has to be read as it was written.
Whoever shows a text of a mod shows it as plain text and cuts it where there is no more room. The port cuts a name behind 80 characters. In the menu
it shows up to 160 characters of `about`, both for the mod and for each setting, with line ends turned into spaces.

**`changes`** decides which saves are used and whether a recording names the mod:

| | |
|---|---|
| `look` | only picture and sound |
| `play` | it changes how the game plays. The normal saves are used. They are copied before, and the best times in them stay as they are (section 15) |
| `mode` | Adds a way to play. Other stories stay as they are. The game uses your normal saves and copies them once before the first start. Best times work as usual. Settings take effect the next time you start the game. |
| `progress` | it gives things, or opens or skips parts. Its saves are kept apart from the normal ones |

Without this entry it is `look` if the mod has textures and nothing else, and otherwise `play`. A mod with files, numbers or code is never treated as `look`,
whatever it says.

**A setting** has a `key` (1 to 40 of `a-z 0-9 _`, a letter first, each one once), a `kind`, a `name`, its `usual` value, and `about` if there is more to say. A
name is a few words without a full stop, and whole sentences belong into `about`. A mod with many settings can give each a `group`, a heading in one line. It
stands once above consecutive settings with the same heading. See [Settings in groups](examples/mods/settings-in-groups/mod.json).
A setting that works only with the files in the mod’s `from_disc` may have `"from_disc": true`. Its help then says whether those files are here.
In the game, F1 → Mods changes the same settings as the launcher. Both count from the next start.

| `kind` | Its value | It also has |
|---|---|---|
| `tick` | `true` or `false` | |
| `number` | from `from` to `to`, both included | `from`, `to` and `step`: `from` is smaller than `to`, and `step`, by which the launcher goes up and down, is larger than 0. These and `usual` have at most nine digits before the point and six behind it |
| `choice` | the key of one of its choices | `choices`: 1 to 100 pairs of a key, as for a setting, and a name. In a mod they are numbered in this order, from 0 on |

The usual value has to be one that is allowed. Whoever counts the steps of a number does it with decimal fractions (`decimal` in .NET), so that three steps of
0.1 are 0.3, and never goes beyond `to`.

**`from_disc`** is for files that only the Japanese disc has, for example a place that was left out of the other versions. Nobody may give them away in a mod. So
the mod only names them, and each player takes them from an image of that disc of his own, the one behind `jp_disc` in the settings:

| Entry | Has to be there | What it is |
|---|---|---|
| `disc` | yes | `jp`, the only one so far. With another word there the mod is `newer`, and the port does not look at the rest |
| `files` | yes | 1 to 100 paths as in the folder `files\`, with `/` between their parts: a file, or a folder with all that is in it. Capitals do not matter, and `.sz` can be left away. The files that belong together have to stand in one path, because a damaged file costs all that its path names (section 6) |
| `without` | no | up to 1,000 paths of files and folders in there that the mod does not want. If another mod wants them, the game has them all the same |
| `what` | yes | what comes from there, for the player, in one line, with a capital and without a full stop: `Eight more places`. The port and the launcher put it into sentences: "No image of the Japanese disc is chosen, so this is missing: Eight more places." |
| `needed` | no | `true`: the mod is left out if the player has no such image. Without this entry, or with `false`, it runs without the files |

Section 6 has the rules for the files. A path that the Japanese disc does not have, mostly a typing error, is no mistake that stops the mod: the log and
`--check-mods text` name it. If the Japanese disc is the one in the game, everything is there already, and the entry does nothing. Without a mod that has
this entry the port does not open a second image. A mod with it is never treated as `look`.

A mod that can run without the files has to ask before it leads the player there, with `ae3_has_file("stage/asia_c/area.luc")` in its code, because the game stops
if it cannot find a place. A script has no way to ask. In what is asked for, capitals count. The files alone do not make a place reachable either: the game only goes to
the areas in its own list, so the mod has to add the place there. [The guide](README.md#from-the-players-japanese-disc) shows how.

---

## 4. list.json

What the player has chosen. Both the launcher and the game's menu write it, first as `list.json.new`, which then takes the place of the old one.
Each keeps `list.json.saving` open for itself while it works and reads the list again before every change. The game changes just the switch or setting
you chose. It puts a newly enabled mod above any mod it needs. Changes take effect at the next start.
The list cannot give permission to run code. When installing by hand, take only the mod's own folder from a zip file. Keep your own list and settings.

```json
{
  "format": 1,
  "mods": [
    { "id": "sharp-signs", "on": true },
    { "id": "moon-jump", "on": true, "saves_apart": true,
      "settings": { "height": "moon", "fall": 0.3, "extra": true } },
    { "id": "old-costumes", "on": false }
  ]
}
```

The first mod is the highest one: **the higher mod wins**.

| Entry | Without it | What it is |
|---|---|---|
| `id` | the entry is passed over, with a line in the log | the mod. The same id twice: the higher one counts |
| `on` | `false` | whether it runs |
| `saves_apart` | `false` | the player wants its saves apart. `false` changes nothing for a mod that is `progress` |
| `settings` | the usual values | by their keys. A value that `mod.json` does not allow counts as the usual one, with a line in the log |

- Both programs keep entries they do not know. This includes the old `code_allowed`, which has no effect.
- A mod that is in the folder and not in the list is off.
- When a mod's folder is gone, its entry is ignored, even if it was on. Its choices count again if the mod comes back.
- When an update leaves old mods beside the program, the port skips those by Open-Ape that the new release no longer lists. This does not apply to a separate
  folder for the player's mods or to `--mod`. Giving Open-Ape as the author never gives permission to run code.
- Without a `list.json` no mod runs. If the file cannot be read, no mod runs either, and the player reads why.

---

## 5. Sums

They say whether a mod is still the same one. The launcher takes them from the port's `--check-mods` answer.

**`sum`** is the SHA-256 of a text that has one line for each file of the mod:

    <path with />|<size in bytes>|<SHA-256 of the contents, 64 digits with small letters>

with a line feed (0A) behind each line, also behind the last one. The lines are sorted by the bytes of the path in UTF-8. `picture.png`, `README.txt`,
`LICENSE.txt` and everything in `source/` are not in it: they change nothing in the game. [`examples/mods/moon-jump`](examples/mods/moon-jump) has these two
lines, and so the `sum` `4b8b3bdd25a5ccf6f2b8647525d09e2bc195f3810ad84ddd0324d1eafbc1412e`:

    files/etc/my_menu/moon.txt|8|b0e76ff73bda4879cbe86fd7040b54dda54b7dfd96a4f2c0724c07814da7fefd
    mod.json|1012|91f9e73c1343cb8cf2c1ab5c9a1be629d105f288c4f91f6bb1635f5ca6844ade

**`code_sum`** is the same over the files in `code/` and `scripts/` alone, whose paths still begin with `code/` and `scripts/`. If a mod has neither, its
`code_sum` is empty. So the player is asked again when the code has changed, and not because of a new picture. With a single file in `code/`, `a.o` with the
three bytes `abc`, it is `ddc0122df9fd074bcfbbea1221bdb751b9a936020c49a6cac19a60552409c3f9`.

**Permission to run code** belongs in the port's settings file, usually `ae3-port.ini`. Both a start and `--check-mods` use the file named by `--settings`.
After you agree, the launcher writes the mod's id and its `code_sum` there before switching it on. Switching it off keeps the permission.
The port only reads these lines. Mods supplied with the port need none. The kit writes permission for its own helper in its test folder.

Without the launcher, use the *Code sum* row on the game's *Mods* page or the log of a start that left the mod out. You can also get the id and
`code_sum` from `ae3-port.exe --check-mods json`. Only if you trust the code, put one line per mod under `[allowed code]`. For example,
a mod named `moon-jump` with just the three bytes above in `code/a.o` would have this entry.

```ini
[allowed code]
moon-jump = ddc0122df9fd074bcfbbea1221bdb751b9a936020c49a6cac19a60552409c3f9
```

**`mods\sums.txt`** is there because a mod can have thousands of pictures, and nobody wants to wait for their sums at each start. The port notes the sum of each
file there, with its size and the times at which Windows has last changed it, and works out anew only what is not as it was. What lies in `code/` and `scripts/`
it works out each time and never looks up. The file comes when there is enough to remember, 500 files or 16 MB, and after each 2,000 files or 256 MB of a large
mod. So a first look that somebody has cut off was not for nothing. A damaged file is not used, and nothing but the port has to read it: its form can change.

---

## 6. Files of the game

The archive of the game, `DATA.BIN` on the disc, has a few thousand files, by a path such as `debug/us/etc/charselect/ui.pck.sz`. A mod can put files of its own
in their place and add new ones. The archive itself stays as it is: the port lays the files of the mods over it.

**Paths in `files\` begin behind the first two folders of the archive**, `debug/us`, `debug/jp`, or `debug/uk`, `debug/fr`, `debug/de`, `debug/es`, `debug/it`
on the European disc:

| In the mod | On the American disc | On the European disc |
|---|---|---|
| `files\sound\se\gmecha.hd` | `debug/us/sound/se/gmecha.hd` | the same behind `debug/uk` and each other language folder that has this file |
| `files\etc\charselect\ui.pck` | `debug/us/etc/charselect/ui.pck.sz`, and the port packs it | the same way |
| `files\stage\my_area\start.luc`, which no disc has | a new file `debug/us/stage/my_area/start.luc` | a new file in each of the five language folders, because the game looks for it in the one of its language |
| `files.eu\...` | nothing | as `files\` |
| `files.de\...` | nothing | only in `debug/de`, replaced or new |

- **Packed files.** Where the disc has a file only with `.sz` behind its name, the mod can bring it with its own name, and the port packs it. A new file whose
  name ends in `.pck`, `.eff`, `.eft`, `.xml` or `.tm2`, or which is called `monkeytext*.bin`, becomes a packed one too, because on all three discs there are
  only packed ones of these kinds. A mod can also bring the packed file itself, with `.sz` in its name. If both lie in the same folder, the packed one counts.
  That is: four bytes with the size of the contents, the lowest first; the contents packed as in RFC 1951 (deflate); four bytes with their Adler-32, the highest
  first. If the port cannot unpack it, the game gets the file from the disc. Like the game, the port does not check the Adler-32.
- The port packs at each start, in the background, about 40 MB in a second, and keeps the result in the memory of the PC. So a mod with many or large files
  had better bring them packed.
- **Sizes.** A packed file has at most 32 MB of contents, every other one at most 2 GB. An empty file counts as one zero. The path in the archive, from `debug/`
  on, has at most 255 bytes in UTF-8, because the game stops at a longer one. `Thumbs.db`, `desktop.ini` and `.DS_Store` count as not there.
- **Capitals.** For a file that the disc has they do not matter: `files\Sound\SE\Gmecha.hd` takes the place of `sound/se/gmecha.hd`. For a new file they count,
  because the game looks for exactly this name. A folder that the disc has keeps the spelling of the disc.
- **What is new is in the log.** The versions of the game do not have the same files. For example, the spoken lines in `sound/stream/` are single files on the
  American and the Japanese disc, and on the European one they lie inside of a large one for each language, `sound/stream.bin`. A mod with one of them adds a new
  file there, which the game never looks for.
- **Whole folders.** In a few places the game asks for a list of all that a folder has. It has room for 64 files there, those of the disc included, and for 1,024
  bytes with their names: the letters of each, and five more. What a mod brings beyond that is not in the list, and the log names it. `--check-mods` says it
  already if the mod alone has too many for the folder of a stage.
- **Scripts** (`.luc`) may be plain text: the game's Lua 5.0 reads text as well as what its compiler makes. The game runs all of them in `stage/<area>/` in the
  order of their names, byte by byte, so capitals come first, and then calls `setupArea`. The disc has one in each stage, `area.luc`. A new one can go around the
  `setupArea` in it only if its own name comes behind: `fog.luc` does, and `Fog.luc`, `aaa.luc` and `area-x.luc` do not. There is no base library. New `.pck`
  files in the folder of a stage are loaded too. If Lua cannot read a script or it fails outside a function, the game never calls `setupArea` and the place is empty.
- **A film** (`movie/*.str`) has to have pictures of the same size as the one whose place it takes, because the game does not look into it for that: 512 x 320 for
  all films of the story. With another size the picture stays black until the film is over. Its subtitles are files of their own, `.sbt` and `.bin`.
- **Files from the Japanese disc** (`from_disc` in section 3) lie in the same way as new files that the mod has in `files\`: with the name and the packing that they
  have there, and on the European disc in the folders of all five languages. The port adds only those that the disc in the game does not have in any language, packed
  or not, and never takes one away. A name with a language in it, such as `text_uk.bin` on the European disc, counts as `text.bin`. If the disc in the game has the
  area already and lacks only single files of it, the port adds those as well, and says so to the maker, because they can change a place that is complete as it is:
  12 areas of the European disc have no `text.bin`, for example. Name only what the mod needs. They lie over the disc in the game and over what the regional content takes from another disc, and below the files of all mods, so
  every mod can have its own version of one.
- **A damaged Japanese image.** The port goes through the files that mods want at each start and in `--check-mods`: it unpacks the packed ones and compares the others
  with check sums. For eight places with 13 MB that takes less than 0.2 seconds. If one of them is damaged, all that this path in `files` names is left out, because
  the game would stop in half a place. The player reads it, and a mod with `needed` is left out. Only the spoken lines in `sound/stream/` are not compared, which a mod
  can take with the European disc in the game.
- **A Japanese image that is not there.** If its drive has not answered after 10 seconds, the start goes on without it. If it goes away while the game runs, the game
  waits until it is there again, as for the disc of the game. Another file in its place then counts as gone. The image should lie on a drive of this PC.
- If a mod has the same file in several of its folders, the one for a language counts most, then the one for the version, then the one in `files\`.
- **Files that languages share.** Most files of the European disc are there once for all languages, in `debug/uk`, and the game looks for them only there: whatever
  lies in `stage/`, `demo/`, `movie/`, `sound/bgm/`, `etc/font/` and `etc/langselect/`, and what begins with `sound/stream/mg` or `etc/monkeybook/mpack_`. Not among
  them are `stage/boss*`, `stage/travel_*`, `stage/space_*`, `stage/specter*` and `sound/bgm/p_*`. So the German names of the monkeys in a stage,
  `stage/castle_a/monkeytext_de.bin`, do nothing in `files.de\`. They belong into `files.uk\`, and `--check-mods` says so.
- **While the game runs** the port keeps the files of the mods open. They can be deleted, and others can take their place, but the game keeps the old ones until its
  end, and no program can write into them.
- The rest of the archive, eleven or twelve programs of the console's second processor, cannot be replaced. The port does their work itself.
- **A sound bank** is a pair of files, `.hd` and `.bd`, and a piece of music has a `.mid` as well. They belong together: whoever replaces one of them has to look
  after the others. If one of them cannot be used, the port leaves out the others with the same name, because they would play wrong sounds.

**A larger file needs more of the game's memory.** All files of a place together, unpacked, may be about 0.4 MB larger than those of the disc in the hub and 1.3 MB
in a stage, and the player notices nothing. Up to about 2 MB in the hub and 3 MB in a stage the game still runs, but does not load the next place ahead any more,
so the way there takes longer. Beyond that it stops. Nobody can know that before, so the log says how large each file of a mod is when the game asks for it for the
first time. If it stops soon after such a line, that is usually the reason.

**Some files have a place with a fixed size**, and the game does not look whether they fit. What is longer is left out: the log says so, and `--check-mods` too if
it is a single file. In a folder it is about all files together, those of the disc included that stay, each rounded up to 16 bytes. The first line that fits a file
counts:

| Files | Bytes, unpacked |
|---|---|
| `player/b_nrm_mini/`, `player/g_nrm_mini/`, `sound/se/stationed.hd` | no limit |
| `player/b_nrm/`, `player/g_nrm/`, `player/ape_mgs/` | 2,621,440 |
| `player/gm_*/` | 102,400 |
| `player/*/` | 1,310,720 |
| `etc/font/*`, only on the Japanese disc | 307,200 |
| `etc/font/seurat_20x20*.apefnt` | 8,316 |
| `etc/font/seurat_20x20*.ttxbin` | 7,172 |
| `etc/font/limited_jis*.apefnt` | 3,656 |
| `sound/se/*.hd` | 12,288 |
| `sound/se/stationed.bd` | 458,752 |
| `sound/se/gmecha.bd` | 94,672 |
| `sound/se/saruvoice.bd` | 30,720 |
| `sound/se/pcvoice_*.bd` | 174,080 |
| `sound/se/p_*.bd` | 51,200 |
| `sound/se/ciscocity.bd`, `sound/se/ciscocity_*.bd`: the sounds of a stage, and behind them in the same place those of the part where the player is | 350,000 and 59,600 |
| `sound/se/toyhouse.bd`, `sound/se/toyhouse_*.bd` | 170,000 and 239,600 |
| `sound/se/bay.bd`, `sound/se/bay_*.bd` | 270,000 and 139,600 |
| `sound/se/space.bd`, `sound/se/space_*.bd` | 50,000 and 359,600 |
| `sound/se/*.bd` | 409,600 |
| `sound/bgm/p_*.bd` | 204,800 |
| `sound/bgm/*.bd` | 444,384 |

---

## 7. Textures

A picture in `textures\`, or in folders inside of it, takes the place of a texture of the game. Its name says of which:

    <sum>-<width>x<height>-<form>.png                    6b52245b94702bf044f4124791af16a4-128x64-t8.png
    <sum>-<width>x<height>-<form>-<palette>.png          only when the texture has these colors

Behind that, and before the `.png`, a blank and any words can stand: `6b52245b94702bf044f4124791af16a4-128x64-t8 way out.png`. `--textures-out <folder>`
(section 12) writes every texture that the game shows with its name, so nobody has to work one out.

| Part | |
|---|---|
| `<sum>` | texture sum 1 of the bytes that the game sends to the graphics chip, 32 digits |
| `<width>x<height>` | of what the game sends, from 1 to 4095. The texture that it makes of that can have another size |
| `<form>` | `t8`: a number for a color of the palette in each byte. `t4`: the same with two of them in a byte, the lower half first. `c32`: four bytes for each point, red, green, blue, alpha |
| `<palette>` | palette sum 1 of the colors, 16 digits. A `c32` texture has none |

**The picture** has the width and the height that stand in its name, both times the same whole number from 1 to 16, and no side has more than 16,384 points. The
game sometimes uses a texture that is larger than what it has sent, or leaves out the last line and column. The port sees to that: the picture only has to fit its
name. It is a PNG file with 8 bits for each color that is not interlaced, or a DDS file with BC7, BC3 or BC1, whose sides are multiples of 4. BC1 knows only solid
and clear, so it is nothing for a shadow, a cloud or a glow. What a file says about its color space does not matter: the numbers count, as on the console. What
cannot be used is a line in the log, and the texture of the game stays. `--check-mods` (section 11) says it beforehand, as far as the name and the beginning
of a file show it.

**Smaller sizes, for the distance.** For a PNG file the port makes them itself. A DDS file has to bring them (mipmaps), and without any the log says that it can
flicker far away. Some textures of the game have smaller pictures of their own, most of them paler than the large one. There the port makes the picture of a mod
paler in the same way.

**Its alpha.** 255 in the picture is the strongest alpha that the texture of the game has at that moment, but at least 128, which is solid on the console. So
the alpha that is drawn is `(a * strongest + 127) / 255`, without the fraction. `--textures-out` writes `(alpha * 255 + strongest / 2) / strongest`, and a
picture that comes back as it was written gives the same texture again.

**Two pictures for the same texture.** Within one mod a picture for one palette counts more than the one for all. If a mod has two with the same name, the one
whose path comes first counts (the order of section 5), with a line in the log. Of two mods the higher one counts (section 16).

**A picture that nobody has painted on.** The files of `--textures-out` say in themselves that they come from the port (`tEXt`, key `ae3-port`: the name, texture sum
1 of the points, and the palette if it does not stand in the name). As long as its points and its name are the same, such a file replaces nothing, and a mod further
down can have a picture for the texture. Within its own mod it still counts more than the picture for all palettes: with its colors the texture of the game is shown.

**What `--textures-out` writes.** Each texture once, in a folder for the part of the game where it came up first, with the colors that it had then and without a
palette in its name. If it looks different later, this file gets its palette into its name, and so do the files for the next eight looks. So each of them is for its
own colors, and where the game has others, for example while something fades, it shows its own texture. Whoever wants one picture for all colors takes the palette
out of the name. If the game has smaller pictures of a texture for the distance, they get no files. Another start with the same folder writes only what is new, up to
20,000 files. What somebody has painted on there stays as it is, and if the port cannot see any more from which colors a picture for all colors was made, it writes
nothing more for this texture.

**What cannot be replaced.** A texture that the game sends in several pieces, that it draws itself, or that is a picture of a film, cannot be replaced yet. The
letters of the game's texts cannot be replaced as a texture at all, because the game puts them together anew for each sentence. They come from the files in
`etc/font`. `--textures-out` leaves out the letters, and the films as well: these are the `c32` textures that are there for no more than eight fields.

**The two sums never change.** All numbers are whole ones of 64 bits without a sign; what does not fit is cut off at the top. `^` is exclusive or, `>>` moves to
the right. A *word* is eight bytes, the lowest first.

```
texture sum 1 of the bytes d[0] ... d[n-1]:
    a = 9E3779B97F4A7C15, b = C2B2AE3D27D4EB4F
    step(x, y):  a = (a ^ x) * 87C37B91114253D5;  b = (b ^ y) * 4CF5AD432745937F;  a = a ^ (a >> 32);  b = b ^ (b >> 29);  a = a + b
    if n is 64 or more:
        s[0] ... s[7] = 1 ... 8
        for each whole group of 64 bytes, and k from 0 to 7:  s[k] = (s[k] ^ word k of the group) * 87C37B91114253D5;  s[k] = s[k] ^ (s[k] >> 32)
        step(s[0], s[1]);  step(s[2], s[3]);  step(s[4], s[5]);  step(s[6], s[7])
    for each whole group of 16 bytes of the rest:  step(its first word, its second word)
    for each byte that is still left:  step(the byte, its place in d)
    the sum is a and b, each with 16 digits, small letters

palette sum 1 of 16 colors (t4) or 256 colors (t8), each as a number of 32 bits with red in the lowest byte, then green, blue, alpha:
    s = 1469598103934665603 (decimal)
    for each color c:  s = (s ^ c) * 1099511628211 (decimal);  s = s ^ (s >> 29)
```

The colors of a palette are in their order from 0 on. Those with 16 bits are made wider first: each of the three colors has 5 bits, which become the upper
ones of 8, and the highest bit becomes an alpha of 128 or 0.

| The bytes `(7 * i + 3) mod 256` for `i` from 0 to n - 1 | texture sum 1 |
|---|---|
| n = 0 | `9e3779b97f4a7c15c2b2ae3d27d4eb4f` |
| n = 1 | `c40ebc9fe74eeb976e97b31c0fb781ca` |
| n = 63 | `168b07eb221412280b811f54ce16946d` |
| n = 64 | `9fa23cfbe93b768a0482c2f3e12de76d` |
| n = 100 | `96d56645215334c26d837b428991e62b` |
| n = 8192 | `046667f036d411fd873694bfe5d22b49` |

| The colors | palette sum 1 |
|---|---|
| `80000000 + i * 111111` (hexadecimal) for `i` from 0 to 15 | `e3035cf6b25aa526` |
| `80000000 + i * 010101` (hexadecimal) for `i` from 0 to 255 | `38e15acda14fdf4a` |

---

## 8. values.json

Numbers that stand in the game's program from the start, and that the mod wants to be others. A list:

```json
[
  { "at": "0062A0F0", "kind": "f32", "was": 1.0, "is": "$fall", "about": "how fast you fall" },
  { "at": "0062A0F4", "kind": "s16", "was": [10, 20, 30], "is": [10, 25, 40] },
  { "at": "0062A100", "kind": "f32", "was": 6.0, "is": { "$height": { "low": 7.0, "high": 9.0, "moon": 15.0 } } },
  { "at": "0062A104", "kind": "f32", "was": { "us": 1.0, "eu": 1.2, "jp": 1.0 }, "is": 2.0, "discs": ["us", "eu"] }
]
```

| Entry | |
|---|---|
| `at` | the address in the American version, eight hexadecimal digits with large or small letters, a multiple of the size of the number. The port knows where that is in the other two versions |
| `kind` | `u8`, `s8`, `u16`, `s16`, `u32`, `s32`: whole numbers of so many bits, without and with a sign. `f32`: a decimal number |
| `was` | what stands there on the disc: a number, a list of numbers that follow each other, or an object with one of the two for each version of the game that the entry is for. An `f32` is compared as an `f32`: 4.2 is right where the disc has 4.19999981 |
| `is` | what the mod wants there, as many numbers as in `was`. In place of numbers: `"$key"`, the value of a setting that is a number or a tick (0 or 1); or an object with `"$key"` alone in it, and in there the numbers for each choice of that setting, or for `yes` and `no` of a tick |
| `discs` | only for these versions; without it for all that the mod is for |
| `about` | what it is about, for people, in one line of at most 80 characters: "how fast you fall". The launcher shows it if two mods want this number |

- **`was` has to be right.** It is compared with the player's own disc, never with what another mod has written. If it is wrong, or if this version of the game
  has nothing like that address, the whole mod is left out: with a wrong address it would change something that nobody meant.
- Where the code of the game stands, nothing can be changed this way.
- **Decimal numbers inside of a calculation cannot be changed this way.** On the disc most of them lie beside the data, but the compiled game has its own copies
  in its code. The port knows these places and leaves such a mod out. Go around the function that uses the number (section 9).
- Some lists that belong to a single function are part of the compiled game and are not read from the console's memory either. A change there is accepted and does
  nothing. That needs program code.
- A number has to fit into its kind. If the value of a setting goes into a whole number, it is rounded to the nearest one, halves away from 0, and `from` and `to`
  of the setting have to fit into that kind.
- A mod cannot have two entries for the same number and the same disc.
- The numbers are written once, before the first instruction of the game runs. What is not on the disc cannot be changed here: variables that the game sets to 0
  when it starts, and what it makes while it runs. In the American version that is everything from `0072C5D0` on. A mod that tries it is left out, because that
  needs program code.
- In sentences a number has as few digits as give the same number again: 1, 4.2.

---

## 9. Program code

Object files (ELF, x86-64 with 32-bit pointers, relocatable) that the kit in `tools/modkit` makes from C or C++.
[`ae3_mod.h`](../../tools/modkit/include/ae3_mod.h) is the interface.

**A mod with program code can do everything on a PC that its player can do.** The port does not run any before the player has allowed it, and nobody can check
from outside what it does.

- `code\*.o` is for all three versions of the game. If there is a folder with the name of a version, `code\SCUS_975.01\`, `code\SCES_536.42\` or
  `code\SCPS_150.96\`, that version uses only what is in there, `needs.json` included. A mod needs such a folder if a function that it uses passes its arguments
  in another way in one of the versions. If there are only folders for other versions, the code is not for this one.
- Several objects of a mod are loaded in the order of their names, and see the names of each other. Together they have at most 16 MB.
- The kit builds a file in the usual or in the exact form; `ae3_mod.h` describes both. In the usual form only whole numbers, pointers and `f32` travel as in the
  game. A file with a function of the game that takes or gives anything else needs the exact form.
- Beside the objects lies `needs.json`, which the kit writes:

```json
{
  "format": 1,
  "interface": 0,
  "made_with": "kit 0.1.4, clang 21",
  "discs": ["us", "eu", "jp"],
  "forms": {
    "0051E198": { "in": ["a0"], "out": "left" },
    "0051E98C": { "in": ["a0"], "out": "left" },
    "004DD63C": { "in": ["a0"], "out": "" }
  },
  "calls_only": ["004DD63C"],
  "may_be_missing": ["0051E98C"]
}
```

| Entry | |
|---|---|
| `interface` | `AE3_INTERFACE` of the kit. If the port knows only a smaller number, the mod needs a newer port |
| `made_with` | for people |
| `discs` | the versions for which this code is |
| `forms` | each function of the game that the code goes around, replaces or calls, by its American address, and how it passes its arguments: `in` and `out` as `game.json` of the compiled game had them then. A function that only another version has stands there with its whole name, as `func_JP_001E80D0`. If the version that runs does not have one of them, the mod is `broken` |
| `calls_only` | those of them that it only calls |
| `may_be_missing` | those of them that a version may not have (`AE3_WRAP_IF_THERE`). Where the function is missing, its form is passed over. Without this entry none |

How the compiled game passes arguments comes from its sources and can get better. If `game.json` of the version that runs says something else than `forms`, the
mod is left out and has to be built again: otherwise it would go wrong without a word. Without `needs.json` nobody knows that, so then it is left out too.

**What a mod keeps** with `ae3_keep` lies beside the saves of the game, in `<folder of the memory cards>\mods\<id>\`: `always.bin`, and in the folder `us`, `eu`
or `jp` the files `0.bin` to `5.bin` for the six saved games of that version, because the saves of all three lie in the same place. These files hold what the mod
has given, nothing else, and are written only when the game has saved.

`s32 ae3_drawing_room(s32 bytes)` asks for space for the drawing commands of one picture, in `start` or later. It returns the largest request so far,
rounded up to a multiple of 128 bytes, at least the game's usual 0x170000. The room counts from the beginning of the next picture until the end of this run.
For more than that, the two pictures use separate halves outside the game's heap. A request below 1 or above 8388608, or one the port cannot meet, returns 0
and leaves the drawing room unchanged.

---

## 10. start.txt

How the last start went that somebody played with mods. The port begins the file anew with each such start and writes every line through to the disk before it
does the next step, so the last line is there whatever happens then. If no mod is on in a start, the port removes the file: what happens in that start has
nothing to do with a mod.

```
bad starts 0
port 0.1.4, 2026-12-27 21:30:00
mods moon-jump 1.0.0, sharp-signs 1.2.0
begins
loads moon-jump
loads sharp-signs
loaded
runs
ended
```

The third line has the mods that are on, with their versions, the highest first. From the fourth line on, the last whole line is the state:

| Line | What has happened |
|---|---|
| `begins` | the port knows which mods are on |
| `loads <id>` | it looks into the files of this mod, or, later, loads its program code. So a mod can have this line twice |
| `loaded` | all are loaded, and the game begins |
| `runs` | the game has run for ten seconds |
| `ended` | the player has ended it, or it could not go on for a reason that has nothing to do with mods, such as a disc or a folder that is not there. It also stands there while the port asks whether to go on from an earlier start; after the answer the file begins anew |
| `stopped <id>` | it has stopped by itself in this mod or while that was being loaded, or the mod has given up. The game stops as well if it stands still for ten seconds, or for three behind a window that the player has closed |
| `stopped -` | it has stopped by itself, and nobody knows whether a mod has to do with it |

`bad starts` says how many starts in a row before this one have come neither to `runs` nor to `ended`.

**What the next start does with it**, before it looks into any mod, if somebody plays, mods are on, and neither `--without` nor `--mod` is given:

| The last start | |
|---|---|
| no file, or one that cannot be understood; `ended`; `runs`; `stopped -` after `runs` | nothing |
| did not come to `runs`, for the first time | "The last start with mods did not get going. (*Moon jump* was being loaded.) Start without mods this time?" *Yes* is the usual answer. The words in brackets are there after `loads <id>`, also if `stopped <id>` stands straight behind it. After `loaded` and `stopped <id>` they are "(It stopped in *Moon jump*.)". Otherwise there are none |
| did not come to `runs`, for at least the second time in a row | no question: "The last starts with mods did not get going, so this one goes without them." |
| `stopped <id>` after `runs` | "The game stopped in the mod *Moon jump*. Start without it this time?" |

If the mod that the file names would not run in any case, because it has been switched off by now, or one that it needs, nobody is asked. An answer counts for
one start and changes nothing that is stored. If the saves were kept apart because of a mod that is left out now (section 15), the port also says: "The game then
has your normal saves, and those with mods stay as they are."

If the port cannot write the file, as on a full disk, it removes the old one, so that nobody is asked about an earlier start. The log says so, and the game goes
on.

---

## 11. --check-mods

`ae3-port.exe --settings <ae3-port.ini> --disc <image of the disc> --check-mods json` looks at all mods that are there and prints what it thinks of them. It
opens no window and starts no game, no code of a mod runs, and nothing of a mod or of the player is changed. Only what is missing is written: `ae3-port.ini` with
the usual settings, and `mods\sums.txt` (section 5). The exit code is 0. A tool needs no rules of its own: it shows what stands here. `--check-mods text` prints
the same for a person, in a form that can change. It also has what a maker wants to know: entries that nobody knows, each with its line.

The disc is the one that the next start would get. Without `--disc` it is the one behind `disc =` in the settings. The launcher does not write that line, so it
always names the disc here.

One JSON object in each line, in UTF-8. The launcher reads up to 20,000 mods and 16,777,216 characters, and a longer answer counts as none. 800 mods that all
replace the same files need half a million. The first line is about the port:

```json
{"format":1,"port":"0.1.4","interface":0,"disc":"us","compared":true,"cards":"cards with mods","says":[]}
```

| Entry | |
|---|---|
| `port` | its version |
| `interface` | the highest number of `ae3_mod.h` that it knows |
| `disc` | the version of the game that it would start: `us`, `eu`, `jp`. Empty if it knows no disc; then nobody is left out because of a version, and numbers and code are not compared with the game. A mistake in `values.json` itself shows all the same |
| `compared` | True when the port loaded the game for the identified disc to check numbers and code. A known disc alone is insufficient. If false or absent, do not count the report as a full game comparison. |
| `cards` | the name of the folder with the saves that a start would use now |
| `says` | sentences for the player about the whole list, for example that `list.json` cannot be read |

Then one line for each mod. First come those in the player's `list.json`, in order. Next come any others supplied with the port in the order of its own list,
then the rest by their ids. The port's list gives only the order when the player has a separate folder. Each mod is looked at as if it were switched on, with the
others as they are. `on = no` in the settings, `--mods off` and `--without` change nothing in that, but `cards` is what such a start would use. If
`--mod <folder>` is given as well, that one comes before all others, and its code counts as allowed. Another mod with the same id gets no
line then:

```json
{"id":"moon-jump","folder":"C:\\Games\\mods\\moon-jump","name":"Moon jump","version":"1.0.0","from":"player","state":"fits","kinds":["values","code"],"changes":"progress","source":true,"sum":"9a…","code_sum":"5f…","from_disc":{"disc":"jp","what":"Two more places","needed":false,"state":"none"},"wins":[{"over":"slow-swim","in":"how fast you fall"}],"says":["No image of the Japanese disc is chosen, so this is missing: Two more places."]}
{"id":"wild-steps","folder":"C:\\Games\\mods\\wild-steps","name":"Wild steps","version":"0.1.0","from":"player","state":"asks","kinds":["code"],"changes":"play","source":false,"sum":"77…","code_sum":"1c…","wins":[],"says":["It has program code that you have not allowed yet."]}
{"id":"old-costumes","folder":"C:\\Games\\mods\\old-costumes","name":"Old costumes","version":"1.0.0","from":"player","state":"left out","why":"disc","kinds":["files"],"changes":"play","source":false,"sum":"02…","code_sum":"","wins":[],"says":["It is for the Japanese disc, and yours is American."]}
```

| Entry | |
|---|---|
| `id` | also for a mod whose `mod.json` cannot be read: then it is the name of the folder, with small letters if that makes an id, and otherwise in one line and cut as a name is |
| `folder` | the whole path of its folder. Two mods can have the same `id`, and a folder can have another name, so whoever opens or deletes a mod goes by `folder`, never by `id` |
| `name`, `version` | from `mod.json`. If that cannot be read: the name of the folder, and nothing |
| `from` | `port`: it came with the port. `player`: it lies in the player's folder |
| `state` | `fits`; `asks`: everything is right, but its code is not allowed yet; `left out` |
| `why` | only with `left out`: one of the words below |
| `kinds` | what it has, of `textures`, `files`, `values`, `code` |
| `changes` | `look`, `play`, `mode` or `progress`, as the port treats it |
| `source` | whether it has a folder `source` |
| `sum`, `code_sum` | section 5. Both are empty if its folder is not there, has no `mod.json` or passes a limit of section 1 |
| `from_disc` | only if the mod has this entry (section 3): `disc`, `what`, `needed`, and `state`, which says how it is with that disc, see below |
| `wins` | of mods that are on: over which lower one, and in what (section 16). If it is the same kind of thing more than three times with one of them, the third entry has the number of the rest: `{"over":"old-signs","in":"12998 more textures"}` |
| `says` | sentences for the player, without the name of the mod. With `left out` the first one is the reason. A mod that fits can have some too, for example if it brings only one half of a sound bank, a picture with the wrong size, a file that is too long for its place in the game, or more files for a stage than the game finds. If a higher mod replaces the same function: "*Moon jump* takes the place of a part that it needs too, so it may do nothing." |

**The state of the second disc.** The port looks for the image behind `jp_disc` in the settings, or behind `--jp-disc` in the command line, and only if a mod has the
entry: at its size, its program, its table of files, and at the files that the mod wants. That takes a few tenths of a second, and at most 10 seconds if the drive
does not answer.

| `state` | When | The sentence in `says`, if the mod fits |
|---|---|---|
| `own` | the Japanese disc is the one in the game | none |
| `here` | the image is there | none |
| `here` | the image is there, and a file on it that the mod wants is damaged | A part of the image of the Japanese disc is damaged, so a part of this is missing: *Two more places*. Make the image again from your disc. |
| `none` | the player has not chosen any | No image of the Japanese disc is chosen, so this is missing: *Two more places*. |
| `gone` | it is not where it was, or its drive is not there | The image of the Japanese disc cannot be found, so this is missing: *Two more places*. |
| `gone` | its drive is there and does not answer | The image of the Japanese disc cannot be read, because its drive does not answer, so this is missing: *Two more places*. |
| `wrong` | it is of another disc, or not whole, or no image | The chosen image of the Japanese disc cannot be used, so this is missing: *Two more places*. *This is the European version of Ape Escape 3.* |

**Why a mod is left out.** The port looks at its folder and `mod.json` first, then at the mods that it needs, then at its numbers and its code, and last at
whether it goes together with the others. The first thing that is wrong counts. The words in slanted letters stand for others:

| `why` | When | The sentence |
|---|---|---|
| `broken` | `mod.json` is missing | There is no mod.json in its folder. |
| `broken` | a program or script forbidden by section 1 | This mod contains a program (*example.exe*). Mods for this port never need one. |
| `broken` | a limit of section 1 is passed | It has *a path with more than 200 characters*. It has *more than 20,000 files*. It has *a link, "files/etc"*. It has *"data/aux.txt", a name that Windows keeps for itself*. It has *"files/A.txt" twice, with other capitals*. |
| `broken` | the whole path of a file is too long | The path of *"files/etc/my_menu/moon.txt"* is too long for Windows in this folder. |
| `broken` | another program does not let the port read it, or the disk is damaged | Its file *"files/etc/my_menu/moon.txt"* cannot be read. |
| `broken` | `mod.json` cannot be read | mod.json, *line 3, column 14: a comma or ] is missing*. |
| `newer` | the `format` of `mod.json` is higher than the port knows, whatever else is wrong in it | It needs a newer version of the port. |
| `broken` | an entry is missing, or is not what this page says | mod.json, line 1, column 1: "version" is missing. |
| `broken` | the entry `game` names another one | It is for another game. |
| `broken` | its folder has another name than its id | Its folder has to have the name of its id, *moon-jump*. |
| `broken` | the same id comes with the port | The port has a mod with this id already. |
| `broken` | another mod of the player has the same id | There is another mod with this id already. |
| `newer` | it has `texts\` or `scripts\` | It needs a newer version of the port. |
| `disc` | it is not for this version of the game | It is for the *Japanese* disc, and yours is *American*. |
| `other_disc` | it needs the second disc, and no image is chosen | It needs the Japanese disc as well, and no image of it is chosen. |
| `other_disc` | the image is not there | It needs the Japanese disc as well, and its image cannot be found. |
| `other_disc` | the drive with it does not answer | It needs the Japanese disc as well, and its image cannot be read, because its drive does not answer. |
| `other_disc` | it cannot be used | It needs the Japanese disc as well, and the chosen image cannot be used. *This is the European version of Ape Escape 3.* |
| `other_disc` | a file on it that the mod wants is damaged | It needs the Japanese disc as well, and a part of the chosen image is damaged. Make the image again from your disc. |
| `needs` | another mod is not there | It needs *shared-menu 1.2.0*, which is not here. |
| `needs` | the other one is off | It needs *Shared menu*, which is switched off. |
| `needs` | the other one is too old | It needs *Shared menu 1.2.0*, and version *1.1.0* is here. |
| `needs` | the code of the other one is not allowed yet | It needs *Shared menu*, whose program code you have not allowed yet. |
| `needs` | the other one is left out | It needs *Shared menu*, which is left out. |
| `broken` | something is wrong with `values.json` | values.json, *line 3, column 11: an address has eight hexadecimal digits*. |
| `broken` | the code of the game stands there | values.json, *line 3, column 11*: at *001000A8* there is code, and only numbers can be changed. |
| `broken` | the number belongs to a calculation | values.json, *line 3, column 11*: the number at *0070F938* is part of a calculation, and changing that needs program code. |
| `broken` | the number is not on the disc | values.json, *line 3, column 11*: the number at *0073B658* is not on the disc: the game makes it while it runs, and changing that needs program code. |
| `value` | a number is not what `was` says | It does not fit the *European* version: at *0062A0F0* there is *1.5*, not *1*. |
| `value` | this version of the game does not have the address | It does not fit the *Japanese* version, which has nothing at *0062A0F0*. |
| `broken` | there is a folder `code\`, and no object in it | There is no program code in its folder "code". |
| `broken` | something is wrong with `needs.json` or with an object | *code/moon.o*: *it is cut off*. |
| `broken` | its objects are larger than 16 MB together | Its files with program code are larger than 16 MB together. |
| `newer` | the `format` or `interface` of `needs.json` is higher than the port knows, or the code asks for something of the port that this one does not have | It needs a newer version of the port. |
| `disc` | the code is not for this version of the game | Its program code is for the *Japanese* disc, and yours is *American*. |
| `older` | `forms` does not fit any more, or `needs.json` is missing | It was made for an older version of the port and has to be built again. |
| `closed` | it wants to go around, or to replace, a function that the port does itself | It wants to change a part of the game that the port does itself (*CreateThread*). |
| `not_with` | one that runs and is higher in the list does not go together with it | It does not work together with *Low gravity*, which is higher in the list. |

With `asks` the sentence is "It has program code that you have not allowed yet.", or "Its program code has changed since you allowed it." if the mod's line under
`[allowed code]` has another sum. It does not run then, so mods that need it are left out as well, and none is left out because it does not go together with it.

Two reasons nobody knows before a start, so they stand in its log alone: "There is no room for its program code. All mods together have 8 MB." and "It needs the
file moments.o of the port, which is missing or damaged. Unpack the port once more, with all its files."

---

## 12. Settings and options

In `ae3-port.ini`:

```ini
[mods]
; no: the game starts without any mod, and the choices in the list of mods stay as they are.
on = yes
; Folder with the mods. The launcher keeps the list in it.
folder = mods
```

A folder that is not a whole path counts from the folder of `ae3-port.ini`. An empty one is `mods`. If you name another one and it is not there, the game starts
without mods, and the log says `Settings, the folder of the mods is not there: E:\mods`.

| Option | |
|---|---|
| `--mods off` | this start goes without mods |
| `--mods <folder>` | this folder with its own `list.json` in place of the player's |
| `--without <id>[,<id>]` | these are left out in this start, and nobody asks about the last one. A launcher that has asked itself, and whose player wants all of them, says `--without -`. An id that no mod has is a line in the log |
| `--mod <folder>` | only once, for makers. This mod runs above all others and nobody has to allow it. The name of its folder does not matter. If a mod with the same id lies in the player's folder or comes with the port, that one counts as not there in this start. Such a start neither reads nor writes `start.txt` |
| `--jp-disc <image>` | the image of the Japanese disc for this start, in place of `jp_disc` in the settings, which stays as it is. For makers |
| `--check-mods json`, `--check-mods text` | section 11 |
| `--textures-out <folder>` | writes the textures that the game shows as PNG files with the names that a mod has to use (section 7). For makers |

The folder behind `--mods` or `--mod` has to be there. Otherwise nothing starts, and a sentence says so: whoever has mistyped it would play without the mod.

A start for a test, which names disc and image on the command line and no settings file, has no mods but those that its command line names.

---

## 13. Lines of the log

Only if a mod is on or left out, or if something is wrong with the list. For people; no program has to understand them.

```
Mods: the player has read: The game stopped in the mod Old menu. Start without it this time? Yes.
Mods: 2 on, 2 left out, interface 0, saves in "cards with mods"
Mod 1: sharp-signs 1.2.0, look, 9a41...
Mod 2: moon-jump 1.0.0, progress, 5f0c...
Mod setting: moon-jump.fall = 0.3
Mod left out: old-costumes: It is for the Japanese disc, and yours is American.
Mod left out: old-menu: It is left out in this start.
Mods: list.json, line 4, column 12: "sharp-signs" stands higher in the list already, and that one counts
Mods: this start is to go without "old-song", and there is no such mod
Mod moon-jump: mod.json, line 7, column 13: format 1 has no entry "colour" here
Mod moon-jump changes 3 numbers of the game
Mod moon-jump: values.json, line 4, column 22: nobody knows the entry "colour"
Mod moon-jump goes around func_0051E198 (0051E4E4 in this version)
Mod moon-jump, field 37211: <what it says itself with ae3_log>
Mod moon-jump: 2.bin, which it keeps beside the saves, could not be written (There is not enough space on the disk)
Mod new-songs: files in place of those of the disc: 12, new files: 1
Mod new-songs, new: debug/us/stage/castle_a/songs.luc
Mod new-songs: debug/us/sound/se/gmecha.bd is left out, because it has 120000 bytes and the game has a place for 94672
Mod new-songs: debug/us/sound/se/gmecha.hd is left out, because it belongs to the .bd with the same name
Mod more-places: files from the Japanese disc: 87 (Eight more places)
Mod more-places: no files from the Japanese disc (Eight more places). No image of the Japanese disc is chosen. Its place is jp_disc in ae3-port.ini.
Mod more-places: the Japanese disc is the one in the game, so nothing is added (Eight more places)
Mod more-places: the Japanese disc has no stage/asia_x
Mod more-places: the Japanese disc has no stage/asia_c/txt.bin, which stands behind "without"
Mod more-places: nothing of stage/asia_c comes from the Japanese disc, because debug/jp/stage/asia_c/ui.pck.sz is damaged there. Make the image again from your disc
Mod more-places: the disc in the game lacks stage/onsen_b/text.bin, but it has the area, so what the Japanese disc adds there can change a finished place. Name only what the mod needs
Mod new-songs: the game wants debug/us/etc/charselect/ui.pck.sz, 462304 bytes unpacked
Mod sharp-signs: 328 of 340 pictures were used
Mod sharp-signs: the textures of 6 pictures did not come up
Mod sharp-signs: 2 pictures were not shown, because others for the same textures count more
Mod sharp-signs: 1 picture is still the game's own, as the port has written it, and replaces nothing
Mod sharp-signs: 2 pictures came too late: their textures were gone before the files had been read
Mod sharp-signs: 3 pictures have no smaller sizes in the DDS file and can flicker far away
Mod sharp-signs: 12 pictures had to wait for others to go, because all together may have 256 MB
Mod sharp-signs: signs/6b52245b94702bf044f4124791af16a4-128x64-t8.png is not a whole number of times as large as its texture: 250x128 for 128x64
Mod sharp-signs: way out.png has not the name of a texture, so nobody can know which one it is for
Textures: 41 textures were written out, 2 of them once more with other colours
```

The sums have all their digits there, and all settings are listed, also those with their usual values. The lines about pictures come when the game ends, at most 40
for a mod about single files, and then `and 27 more like these`. The last one is about `--textures-out`. The number of files from the Japanese disc is what this mod
asks for. Two mods can ask for the same ones.

---

## 14. Recorded buttons

The port writes down what the player presses, in `buttons.txt`, so that a start can be gone through again. If a mod is on that is more than `look`, the second
line of that file names all such mods, the highest first, with version, `sum` and all settings:

    0 mods [{"id":"moon-jump","version":"1.0.0","sum":"5f0c...3d","settings":{"extra":true,"fall":0.3,"height":"moon"}},{"id":"slow-swim","version":"0.1.0","sum":"77b2...e1"}]

The entries use the same ids and settings as in `list.json`. The sums here are shortened. A tick is `true` or `false`, a number has as many digits as it needs,
and a choice is its key. Settings stand in the order of their keys, digits before `_` before letters. Playing a recording grants no permission to run code.

A mod that took files from a second disc has `"jp":[]` after its sum. The array names damaged paths that were left out. For example, `"jp":[2,5]` means the
second and fifth paths in `files`, counting from 1. With no second disc, including when the game itself is Japanese, the entry has no `jp`.
A port older than 0.1.4 does not understand the line and refuses the file, instead
of playing something else.

**Going on from where the game has stopped** uses these mods with these settings in this order, also if the player has switched them off since, and the `look`
ones of today. If one of them is not to be had any more, nobody can go on from there. The player reads why, and the game starts as usual:

| One of them | The sentence |
|---|---|
| is gone, is left out in this start, because it has stopped the game or by `--without` and `--mods off`, or its code is not allowed any more | You cannot go on from that place without *Moon jump*. |
| has another version or another `sum` | You cannot go on from that place, because *Moon jump* is not the same any more. |
| does not run for another reason | You cannot go on from that place without *Moon jump*. *It needs Shared menu, which is left out.* |
| no longer fits the game, after a new version of the port | You cannot go on from that place, because the mods of that time do not fit any more. |
| stands in a damaged line | You cannot go on from that place, because nobody can read *which mods it had*. |
| cannot be loaded, because a file of the port is missing. Only this ends the start, and the next one asks again | You cannot go on from that place without *Moon jump*. It needs the file moments.o of the port, which is missing or damaged. Unpack the port once more, with all its files. |

If only the files from the Japanese disc are missing, the port says so as it does for the disc of the regional content: it goes on when the image is there again, or
starts without going on. If that start did not have them and they are here now, it goes on without them, and so it does with a path that was damaged then.

Behind that stands "Your last save is there." If this start uses other saves than that one did, because the mods of today keep theirs apart and those of that time
did not, or the other way round, it is "This start has your normal saves, and those with mods stay as they are." or "This start has the saves with mods, and your
normal ones stay as they are."

**`--input`** plays recorded buttons only with the mods of their second line, with the same settings and in the same order. Otherwise the start ends with "These
buttons were recorded with other mods, or with other settings of them: *moon-jump 1.0.0 5f0c...*". If the file names no mods and this start has some, it plays
them, and a line in the log says that the game can go another way. If everything is the same but the files from the Japanese disc, the start ends with "These buttons
do not fit this start. They were recorded with files from the Japanese disc. *No image of the Japanese disc is chosen.*" In place of the last two sentences there can be
"They were recorded without the files that a mod takes from the Japanese disc, and this start has them." or "They were recorded with another image of the Japanese disc:
a part of one of the two is damaged."

Kept for later, for switching while the game runs: `<field> mod <id> on`, `<field> mod <id> off`, `<field> mod <id> <key>=<value>`.

---

## 15. Saves

| The mods that are on | The folder with the memory cards |
|---|---|
| one of them is `progress`, or has `saves_apart` | `cards with mods`. One folder for all such mods: a save belongs to a player and not to a mod |
| all others | `cards`, the normal one |

- The two other folders lie beside the normal one and have its name with ` with mods` and ` before mods` behind it.
- Before the normal saves are used with mods that are more than `look`, they are copied into `cards before mods\<date>\`. That does not happen if nobody has
  saved yet, if the newest copy has the same contents, or if there is a copy, the last start had the same mods and the normal saves, and these are as it has left
  them. The newest ten copies stay, and always the very first one. If there is no room for a copy, or a file cannot be read, the start goes without mods, and the player reads why.
- A copy is the whole folder `cards` as it was, with what mods keep in it (section 9). Its name is the time of the PC in the form `2026-12-27 21-30-00`, and the
  order of the names is the order of the copies: if the clock was set back, a new one gets the second behind the newest. It gets this name only when all of it is on
  the disk, so whatever has such a name is whole. Until then it is called `unfinished`, and so is a copy that is being deleted. What a power cut leaves of one goes
  with the next copy.
- A folder with any other name belongs to the player or to the launcher, and the port neither counts nor removes it. So the launcher gives the saves that it puts
  away when it brings back a copy a name like `2026-12-27 21-30-00 put back`.
- While any `play` mod uses the normal saves, the game shows the times of its time trials and says if one is a record, but the save keeps the best
  times that it had. So the share of the game that is finished does not grow by these times either. Only they are held back: the five best results of the throwing
  mini game, for example, are kept as always.
- Nothing ever comes back by itself, neither from `cards with mods` nor from a copy.

---

## 16. When two mods want the same thing

| Both change | What happens | `in` of `wins`, for each one |
|---|---|---|
| the same file | the higher one | `the file etc/charselect/ui.pck` |
| a picture for the same texture | the higher one, also if only the lower one has a picture for just these colors. One that nobody has painted on does not count (section 7) | `the texture 6b52245b94702bf044f4124791af16a4-128x64-t8` |
| the same number | the higher one, for this number | what its `about` says, otherwise `the number at 0062A0F0` |
| the same function, both around it | both run, the higher one outside | nothing: that is how it is meant |
| the same function, both in its place | the higher one, and the lower one is never called | `the function func_0026CC60` |

Two mods that take the same file from the Japanese disc get the same one, so nobody wins. A file that a mod brings itself lies over it, whichever of the two is higher.

On the European disc two mods want the same file if they do so in one language. Two pictures for different colors of the same texture do not meet.
