# Examples for the formats of mods

Right and wrong files for each format in [FORMATS.md](../FORMATS.md), and what has to come of them. A wrong one has its name from what is wrong with it. The
tests of the port and of the launcher read the tables on this page: whoever changes an example changes its line here, and the other way round. Everything in
this folder is made up. Nothing of it comes from the game.

A row begins with the name of the file or folder. An empty cell means that there is nothing to say. Two folders have their tables in a page of their own,
because only the port's tests can use them: [`values/`](values/README.md), numbers of the game, and [`needs/`](needs/README.md), program code.

## JSON: `json/`

For whoever reads the files of mods, in any language. Each right file but `good-depth-32` and `good-one-value` is a list of pairs, and both values of a pair
have to be read as the same. Two files that are too large for this folder are made by the tests: one of more than 1 MB is broken, and one of exactly 1 MB is
good.

| File | | What the port says |
|---|---|---|
| `json/good-pairs.json` | good |  |
| `json/good-comments-and-commas.json` | good |  |
| `json/good-depth-32.json` | good |  |
| `json/good-one-value.json` | good |  |
| `json/good-mark-at-the-start.json` | good |  |
| `json/good-windows-line-ends.json` | good |  |
| `json/broken-empty.json` | broken | line 1, column 1: there is nothing in it |
| `json/broken-only-a-comment.json` | broken | line 2, column 1: there is nothing in it |
| `json/broken-comma-missing.json` | broken | line 3, column 3: a comma or } is missing |
| `json/broken-comma-missing-in-a-list.json` | broken | line 1, column 4: a comma or ] is missing |
| `json/broken-two-commas.json` | broken | line 1, column 4: a value has to stand here |
| `json/broken-only-a-comma.json` | broken | line 1, column 2: a value has to stand here |
| `json/broken-colon-missing.json` | broken | line 1, column 7: a colon is missing |
| `json/broken-comment-before-the-colon.json` | broken | line 1, column 7: a comment cannot stand between a name and its colon |
| `json/broken-value-missing.json` | broken | line 1, column 8: a value has to stand here |
| `json/broken-name-without-quotes.json` | broken | line 1, column 3: a name in quotes has to stand here |
| `json/broken-single-quotes.json` | broken | line 1, column 3: a name in quotes has to stand here |
| `json/broken-cut-in-the-middle.json` | broken | line 2, column 13: it ends in the middle: a comma or ] is missing |
| `json/broken-text-without-end.json` | broken | line 1, column 4: it ends in the middle: a text has no second quote |
| `json/broken-line-break-in-a-text.json` | broken | line 1, column 4: a text cannot have a line break or a tab in it. They are written \n and \t |
| `json/broken-unknown-escape.json` | broken | line 1, column 4: behind \ stands one of " \ / b f n r t u |
| `json/broken-short-escape.json` | broken | line 1, column 7: four digits have to stand behind \u |
| `json/broken-half-of-a-pair.json` | broken | line 1, column 9: the second half of a pair of \u is missing |
| `json/broken-zero-in-a-text.json` | broken | line 1, column 9: a text cannot have a zero in it |
| `json/broken-two-values.json` | broken | line 1, column 4: this stands behind the end |
| `json/broken-bracket-too-many.json` | broken | line 1, column 4: this stands behind the end |
| `json/broken-number-with-leading-zero.json` | broken | line 1, column 3: a comma or ] is missing |
| `json/broken-number-with-plus.json` | broken | line 1, column 2: a value has to stand here |
| `json/broken-number-without-digits.json` | broken | line 1, column 4: a digit is missing |
| `json/broken-number-in-hexadecimal.json` | broken | line 1, column 3: a comma or ] is missing |
| `json/broken-number-too-large.json` | broken | line 1, column 2: this number is too large or too small |
| `json/broken-number-too-small.json` | broken | line 1, column 2: this number is too large or too small |
| `json/broken-word-with-capital.json` | broken | line 1, column 2: a value has to stand here |
| `json/broken-comment-without-end.json` | broken | line 2, column 1: it ends in the middle: a comment has no */ |
| `json/broken-line-separator-in-a-comment.json` | broken | line 1, column 9: this comment has a line end of another kind in it |
| `json/broken-depth-33.json` | broken | line 1, column 33: more than 32 lists and objects are inside of each other |
| `json/broken-not-utf-8.json` | broken | line 1, column 3: this is not UTF-8. The file has to be saved as UTF-8 |
| `json/broken-not-utf-8-in-a-comment.json` | broken | line 1, column 11: this is not UTF-8. The file has to be saved as UTF-8 |

## Mods: `mods/`

This is a whole folder with mods, as in the player's folder. `mods/list.json` belongs to it. The table has what `--check-mods json` says about each one if the
disc is the American one and no image of a Japanese one is chosen. Mods with numbers or program code are not in here, because they need a game: see `values/` and `needs/`. The folder
`mods/.half-unpacked` is not a mod, and nobody says anything about it.

Some things cannot lie in a repository, so the tests make them: a path with 201 characters, 20,001 files, a link, a mod of the player with the id of one that
comes with the port, an object that is cut off, and code that has changed since the player has allowed it.

| Folder | `state` | `why` | the first sentence of `says` |
|---|---|---|---|
| `mods/moon-jump` | fits |  |  |
| `mods/smallest` | fits |  |  |
| `mods/shared-menu` | fits |  |  |
| `mods/low-gravity` | fits |  |  |
| `mods/old-menu` | fits |  |  |
| `mods/unknown-entries` | fits |  |  |
| `mods/test-version` | fits |  |  |
| `mods/needs-an-earlier-test-version` | fits |  |  |
| `mods/needs-each-other-one` | fits |  |  |
| `mods/needs-each-other-two` | fits |  |  |
| `mods/page-without-https` | fits |  |  |
| `mods/words-of-another-form` | fits |  |  |
| `mods/settings-in-groups` | fits |  |  |
| `mods/look-with-files` | fits |  |  |
| `mods/one-picture` | fits |  |  |
| `mods/what-the-sum-leaves-out` | fits |  |  |
| `mods/from-the-japanese-disc` | fits |  | No image of the Japanese disc is chosen, so this is missing: Two more places. |
| `mods/disc-japanese` | left out | disc | It is for the Japanese disc, and yours is American. |
| `mods/disc-european-and-japanese` | left out | disc | It is for the European and the Japanese disc, and yours is American. |
| `mods/needs-one-that-is-not-here` | left out | needs | It needs golden-net 1.2.0, which is not here. |
| `mods/needs-one-that-is-off` | left out | needs | It needs Old menu, which is switched off. |
| `mods/needs-a-newer-one` | left out | needs | It needs Shared menu 1.10.0, and version 1.2.0 is here. |
| `mods/needs-the-finished-version` | left out | needs | It needs Test version 2.0.0, and version 2.0.0-beta.10 is here. |
| `mods/needs-one-that-is-left-out` | left out | needs | It needs Disc japanese, which is left out. |
| `mods/not-with-the-shared-menu` | left out | not_with | It does not work together with Shared menu, which is higher in the list. |
| `mods/needs-the-japanese-disc` | left out | other_disc | It needs the Japanese disc as well, and no image of it is chosen. |
| `mods/newer-format` | left out | newer | It needs a newer version of the port. |
| `mods/newer-with-scripts` | left out | newer | It needs a newer version of the port. |
| `mods/newer-with-texts` | left out | newer | It needs a newer version of the port. |
| `mods/newer-from-another-disc` | left out | newer | It needs a newer version of the port. |
| `mods/broken-no-mod-json` | left out | broken | There is no mod.json in its folder. |
| `mods/broken-comma-missing` | left out | broken | mod.json, line 4, column 3: a comma or } is missing. |
| `mods/broken-no-object` | left out | broken | mod.json, line 1, column 1: an object in { } has to stand here. |
| `mods/broken-no-format` | left out | broken | mod.json, line 1, column 1: "format" is missing. |
| `mods/broken-no-id` | left out | broken | mod.json, line 1, column 1: "id" is missing. |
| `mods/broken-no-name` | left out | broken | mod.json, line 1, column 1: "name" is missing. |
| `mods/broken-no-version` | left out | broken | mod.json, line 1, column 1: "version" is missing. |
| `mods/broken-no-game` | left out | broken | mod.json, line 1, column 1: "game" is missing. |
| `mods/broken-other-game` | left out | broken | It is for another game. |
| `mods/broken-folder-with-another-name` | left out | broken | Its folder has to have the name of its id, silver-net. |
| `mods/broken-id-with-capitals` | left out | broken | mod.json, line 3, column 9: an id has 2 to 40 of a-z, 0-9 and -, a letter first. |
| `mods/broken-id-of-a-device` | left out | broken | mod.json, line 3, column 9: Windows keeps this name for itself. |
| `mods/broken-name-is-a-number` | left out | broken | mod.json, line 4, column 11: a text in quotes has to stand here. |
| `mods/broken-name-with-a-line-break` | left out | broken | mod.json, line 4, column 11: this has to be one line. |
| `mods/broken-name-that-turns-the-letters` | left out | broken | mod.json, line 4, column 11: this has to be one line. |
| `mods/broken-name-empty` | left out | broken | mod.json, line 4, column 11: this cannot be empty. |
| `mods/broken-version-with-two-numbers` | left out | broken | mod.json, line 5, column 14: a version has three numbers of up to six digits, as 1.0.0 or 1.0.0-beta.2. |
| `mods/broken-version-with-seven-digits` | left out | broken | mod.json, line 5, column 14: a version has three numbers of up to six digits, as 1.0.0 or 1.0.0-beta.2. |
| `mods/broken-version-with-arabic-digits` | left out | broken | mod.json, line 5, column 14: a version has three numbers of up to six digits, as 1.0.0 or 1.0.0-beta.2. |
| `mods/broken-version-with-an-open-end` | left out | broken | mod.json, line 5, column 14: a version has three numbers of up to six digits, as 1.0.0 or 1.0.0-beta.2. |
| `mods/broken-needs-from-is-no-version` | left out | broken | mod.json, line 10, column 15: a version has three numbers of up to six digits, as 1.0.0 or 1.0.0-beta.2. |
| `mods/broken-needs-itself` | left out | broken | mod.json, line 9, column 13: this is the mod itself. |
| `mods/broken-changes-unknown` | left out | broken | mod.json, line 7, column 14: this has to be look, play, mode or progress. |
| `mods/broken-disc-unknown` | left out | broken | mod.json, line 8, column 5: this has to be us, eu or jp. |
| `mods/broken-discs-empty` | left out | broken | mod.json, line 7, column 12: one of us, eu and jp has to stand here at least. |
| `mods/broken-setting-without-a-key` | left out | broken | mod.json, line 8, column 5: "key" is missing. |
| `mods/broken-setting-without-usual` | left out | broken | mod.json, line 8, column 5: "usual" is missing. |
| `mods/broken-setting-key-with-a-blank` | left out | broken | mod.json, line 9, column 14: a key has 1 to 40 of a-z, 0-9 and _, a letter first. |
| `mods/broken-setting-of-an-unknown-kind` | left out | broken | mod.json, line 10, column 15: this has to be tick, number or choice. |
| `mods/broken-setting-with-a-key-twice` | left out | broken | mod.json, line 15, column 14: there is a setting with this key already. |
| `mods/broken-setting-group-is-empty` | left out | broken | mod.json, line 12, column 16: this cannot be empty. |
| `mods/broken-setting-from-larger-than-to` | left out | broken | mod.json, line 12, column 15: "from" has to be smaller than "to". |
| `mods/broken-setting-with-step-0` | left out | broken | mod.json, line 14, column 15: a step has to be larger than 0. |
| `mods/broken-setting-usual-too-large` | left out | broken | mod.json, line 15, column 16: this has to be a number from 0 to 1. |
| `mods/broken-setting-number-too-long` | left out | broken | mod.json, line 13, column 13: a number here has at most nine digits before the point and six behind it. |
| `mods/broken-setting-usual-is-no-choice` | left out | broken | mod.json, line 12, column 16: this has to be the key of one of the choices. |
| `mods/broken-setting-without-choices` | left out | broken | mod.json, line 13, column 18: 1 to 100 choices have to stand here. |
| `mods/broken-setting-choice-without-a-name` | left out | broken | mod.json, line 14, column 9: a choice is a key and a name, as ["low", "A little"]. |
| `mods/broken-setting-with-a-choice-twice` | left out | broken | mod.json, line 19, column 11: there is a choice with this key already. |
| `mods/broken-from-disc-without-what` | left out | broken | mod.json, line 7, column 16: "what" is missing. |
| `mods/broken-from-disc-without-files` | left out | broken | mod.json, line 9, column 14: 1 to 100 files or folders have to stand here. |
| `mods/broken-from-disc-that-leads-out` | left out | broken | mod.json, line 10, column 7: this has to be a path as stage/asia_c, with / between its parts, without .. and *, and with at most 200 characters. |
| `mods/broken-from-disc-with-a-star` | left out | broken | mod.json, line 10, column 7: this has to be a path as stage/asia_c, with / between its parts, without .. and *, and with at most 200 characters. |

What the same answer says about four of them beside that:

| Folder in `mods/` | `kinds` | `changes` | `source` | `sum` |
|---|---|---|---|---|
| `moon-jump` | files | progress | true | 4b8b3bdd25a5ccf6f2b8647525d09e2bc195f3810ad84ddd0324d1eafbc1412e |
| `look-with-files` | files | play | false | 464793a0fd83592f43de888cabe304b9407c5fb78b1c62bbc158582146d0bd88 |
| `one-picture` | textures | look | false | d45d133bdbeeee3fc3aaf9feb91020d7b50a99ad4997cd0662f69718544074c4 |
| `what-the-sum-leaves-out` | files | play | true | 09325962bbb5bc444028294be0e84a0158cf9037a4ec40f291b6b1202fe7bcd5 |

Versions in their order. Each one is newer than the one before it:

    1.0.0-99999999999999999999
    1.0.0-1a
    1.0.0-a.0
    1.0.0-a.-1
    1.0.0-beta.2
    1.0.0-beta.10
    1.0.0
    1.0.1
    1.2.0
    1.10.0

## Kinds of files

With which ones the launcher does not take a zip, and the kit makes none ([FORMATS.md](../FORMATS.md#1-where-everything-lies) has the same table). Capitals do
not matter.

| A file that ends with | may lie in a mod |
|---|---|
| `.exe` `.dll` `.com` `.scr` `.sys` `.cpl` `.ocx` `.msi` `.msp` `.msix` `.pif` `.lnk` | nowhere |
| `.bat` `.cmd` `.ps1` `.psm1` `.psd1` `.vbs` `.vbe` `.js` `.jse` `.ws` `.wsf` `.wsh` `.hta` `.sct` `.scf` `.reg` `.url` `.appref-ms` | only in `source\` |

## Lists: `lists/`

Each of these takes the place of `mods/list.json`. The sentence is about the list, or about the first mod that is left out. The last cell has the settings of
`moon-jump` as they stand in recorded buttons.

| File | Runs, the highest first | Is left out, and why | The sentence | The settings |
|---|---|---|---|---|
| `lists/good-order.json` | moon-jump, smallest, shared-menu |  |  |  |
| `lists/good-the-other-order.json` | shared-menu, smallest, moon-jump |  |  |  |
| `lists/good-some-are-off.json` | shared-menu |  |  |  |
| `lists/good-nothing-in-it.json` |  |  |  |  |
| `lists/good-with-settings.json` | moon-jump, shared-menu |  |  | {"extra":true,"fall":0.3,"height":"moon"} |
| `lists/good-usual-settings.json` | moon-jump, shared-menu |  |  | {"extra":false,"fall":0.5,"height":"high"} |
| `lists/good-setting-at-its-end.json` | moon-jump, shared-menu |  |  | {"extra":false,"fall":1,"height":"high"} |
| `lists/good-settings-outside-of-their-limits.json` | moon-jump, shared-menu |  |  | {"extra":false,"fall":0.5,"height":"high"} |
| `lists/good-the-same-twice.json` | smallest, shared-menu |  |  |  |
| `lists/good-one-has-no-folder.json` | smallest |  |  |  |
| `lists/good-with-those-that-need-it.json` | smallest | moon-jump: needs, unknown-entries: needs | It needs Shared menu, which is switched off. |  |
| `lists/good-not-together.json` | low-gravity, shared-menu | moon-jump: not_with | It does not work together with Low gravity, which is higher in the list. |  |
| `lists/good-not-together-the-other-way-round.json` | moon-jump, shared-menu | low-gravity: not_with | It does not work together with Moon jump, which is higher in the list. |  |
| `lists/good-with-broken-ones.json` | smallest | broken-comma-missing: broken, newer-format: newer, disc-japanese: disc | mod.json, line 4, column 3: a comma or } is missing. |  |
| `lists/good-an-entry-without-id.json` | smallest |  |  |  |
| `lists/broken-cut-in-the-middle.json` |  |  | The list of mods cannot be read, so no mod runs. list.json, line 4, column 31: a value has to stand here. |  |
| `lists/broken-newer-format.json` |  |  | The list of mods cannot be read, so no mod runs. list.json is for a newer version of the port. |  |
| `lists/broken-on-is-a-number.json` |  |  | The list of mods cannot be read, so no mod runs. list.json, line 4, column 31: true or false has to stand here. |  |
| `lists/broken-mods-is-no-list.json` |  |  | The list of mods cannot be read, so no mod runs. list.json, line 1, column 24: a list in [ ] has to stand here. |  |

## The last start: `start/`

What the port reads in `start.txt` of the start before, and what it does. "Bad starts" counts those in a row that have come neither to `runs` nor to `ended`,
with this one.

| File | State | Mod | Bad starts | The next start | Without | What the player reads |
|---|---|---|---|---|---|---|
| `start/ended.txt` | ended |  | 0 | starts |  |  |
| `start/ended-before-ten-seconds.txt` | ended |  | 0 | starts |  |  |
| `start/runs.txt` | runs |  | 0 | starts |  |  |
| `start/begins.txt` | begins |  | 1 | asks | all | The last start with mods did not get going. Start without mods this time? |
| `start/loads.txt` | loads | moon-jump | 1 | asks | all | The last start with mods did not get going. (Moon jump was being loaded.) Start without mods this time? |
| `start/loaded.txt` | loaded |  | 1 | asks | all | The last start with mods did not get going. Start without mods this time? |
| `start/loads-for-the-second-time.txt` | loads | moon-jump | 2 | goes without | all | The last starts with mods did not get going, so this one goes without them. |
| `start/begins-for-the-seventh-time.txt` | begins |  | 7 | goes without | all | The last starts with mods did not get going, so this one goes without them. |
| `start/stopped-while-loading.txt` | stopped | moon-jump | 1 | asks | all | The last start with mods did not get going. (Moon jump was being loaded.) Start without mods this time? |
| `start/stopped-before-ten-seconds.txt` | stopped | moon-jump | 1 | asks | all | The last start with mods did not get going. (It stopped in Moon jump.) Start without mods this time? |
| `start/stopped-in-a-mod.txt` | stopped | moon-jump | 0 | asks | moon-jump | The game stopped in the mod Moon jump. Start without it this time? |
| `start/stopped-somewhere.txt` | stopped |  | 0 | starts |  |  |
| `start/last-line-cut-off.txt` | loads | moon-jump | 1 | asks | all | The last start with mods did not get going. (Moon jump was being loaded.) Start without mods this time? |
| `start/windows-line-ends.txt` | ended |  | 0 | starts |  |  |
| `start/broken-empty.txt` | none |  | 0 | starts |  |  |
| `start/broken-something-else.txt` | none |  | 0 | starts |  |  |

## The answer of the port: `check/`

What `--check-mods json` can print, for a launcher.

| File | What a page shows |
|---|---|
| `check/good-every-state.txt` | seven mods: three that fit, one that asks, three that are left out. Moon jump wins over Slow swim. silver-net lies in a folder with another name |
| `check/good-no-mods.txt` | an empty page |
| `check/good-no-disc.txt` | one mod that fits, and no disc is known |
| `check/good-the-list-is-broken.txt` | the sentence about the list, and one mod that fits |
| `check/good-japanese-disc-here.txt` | two mods that take files from the Japanese disc, and both fit |
| `check/good-japanese-disc-own.txt` | the same if the Japanese disc is the one in the game |
| `check/good-japanese-disc-none.txt` | the same if no image of it is chosen: the first one fits and says what is missing, the second one needs it and is left out |
| `check/good-japanese-disc-gone.txt` | the same if the image cannot be found |
| `check/good-japanese-disc-wrong.txt` | the same if the chosen image is of another disc |
| `check/good-japanese-disc-damaged.txt` | the same if a file on the image is damaged. The state is `here` then |
| `check/good-words-for-people.txt` | the name exactly as it stands there, also what looks like the marks of a web page |
| `check/newer-port.txt` | what a later version could say: the mod with its sentence, as one that does not run |
| `check/broken-cut-in-the-middle.txt` | the program has ended too early: "The port did not say which mods fit. Open this page again to try once more. To play without mods, switch off Play with mods." |
| `check/broken-another-program.txt` | an older version of the port, which knows no mods |
