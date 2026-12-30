# The American, the European and the Japanese version

The port runs three versions of Ape Escape 3. **One disc image is enough, and it can be any of the three.** The port looks at the disc and plays the version that is on
it. You never need a second image. Other versions, such as the Korean one (SCKA-20062), do not run.

| | American | European | Japanese |
|---|---|---|---|
| Number on the box | SCUS-97501 | SCES-53642 | SCPS-15096 |
| Size of the image, in bytes | 2,174,091,264 | 3,947,397,120 | 2,221,244,416 |
| Languages | English | English, French, German, Spanish and Italian. The game asks at its start | Japanese |
| Steps a second at the usual setting of 60 and above | 59.94 | 59.94 | 59.94 |
| Steps a second with As on the PS2 | 59.94 | 50 | 59.94 |
| Lines of the picture at the resolution of the console | 448 | 512 | 448 |
| Its folder on the memory card | `BASCUS-97501-0` | `BESCES-53642-0` | `BISCPS-15096-0` |

## What the versions are like

**The European version** keeps its 512 lines, its choice of languages and its films at 25 pictures a second.
To play at 50, choose **Frames per second** under **Picture** and set it to **As on the PS2** before starting.
That choice looks smoothest at 50 or 100 Hz. You can use the same European saves at either rate. A best time
still counts hundredths of a second, though the game checks movement and buttons at different intervals.
Use the same rate for both attempts when comparing close times.

**The Japanese version** has everything in Japanese: texts, voices, films and the names of the characters. Kei is called Satoru there. Its options can show or hide the furigana, the small
letters above the characters that say how to read them.

**The saves are separate**, as on the console. Each version has a folder of its own on the memory card, so all three can use the same card without touching each other's saves, and none
can load a save of another one. After a stop the port offers to go on only with the same disc as before.

**How the port does it.** The versions differ in their code, and in where everything lies in memory. [ae3-decomp](https://github.com/Open-Ape/ae3-decomp) has recovered the source of all three from one
tree. So the port brings one compiled game for each, in `image/SCUS_975.01`, `image/SCES_536.42` and `image/SCPS_150.96`, and loads the one that has the name of the program on your disc. To
ship one compiled game for each version is an idea of [OpenRAC](https://github.com/OpenRAC/OpenRAC). [ARCHITECTURE.md](ARCHITECTURE.md) says more.

**How far it was tried** is in [TESTED.md](TESTED.md). In short: people have finished the American version. A script has played the European and the Japanese one from a new game through both ends,
and a person has played both for three quarters of an hour in all.

## Something from another disc in the American game

With the American disc, and only there, you can take a few things from the European or the Japanese disc, if you own that one as well. All of it is off at first, and then the port opens a second
image only for a [mod that needs one](#something-from-the-japanese-disc-for-a-mod). The [launcher](https://github.com/Open-Ape/open-ape), from its version 0.1.1 on, has a page for it, *Settings*, *Regional content*. Without the launcher, write it into `ae3-port.ini`, under `[game]`:

| Setting | Values | What it does |
|---|---|---|
| `pal_disc`, `jp_disc` | the image files | Your European and your Japanese disc. Only the one that a choice below needs. A path without a drive counts from the folder of the file |
| `voices` | us, uk, fr, de, es, it, jp | The voices of the two characters, their costumes and the bosses, and the name of the publisher at the start, which a voice reads out |
| `dialogue` | us, uk, fr, de, es, it, jp | What is said on the phone, in conversations, by Aki after a stage, by the bosses and in Mesal Gear, and two songs. What the other disc does not have stays American, and with the European one Mesal Gear too |
| `monkey_text` | us, uk, fr, de, es, it | Names and notes of the monkeys, in the stages and in the Monkepedia |
| `jp_costumes` | no, yes | The monkeys 16, 37, 43 and 307 look as in the Japanese version, in their stages and in the Monkepedia |
| `ratchet` | us, uk, jp | The monkey in the secret room of Space-TV Fortress: SAL-3000, or the Ape Ratchet of the European or the Japanese version |
| `films` | us, jp | The films and cutscenes of the story, the videos of stages that come when the title waits, and the voices of the opening. The subtitles stay American, and so do the pictures of the two films that show Japanese writing |
| `title` | us, jp | The logo of the title, how it moves, and the song, which another menu plays too. Also the logo in the corner of the videos that come when the title waits, and the pictures of the opening, which has another end on each disc. The words of the menu stay American |
| `tape30` | us, jp | The trailer on tape 30 of the Home theater |

`us` is the American original, `uk` English from the European disc, and `jp` comes from the Japanese one. For everything in one language set `voices` and `dialogue` to the same, and for Japanese `films` as well. Some sound
effects lie in the same files as the voices and change with them.

Menus and subtitles stay American, the films of the story too unless `films` is `jp`, and so do the stages, passwords, everything that can be unlocked, and the saves. Two texts are special:
SAL-3000 keeps its American name and note, because the European disc has none for it, and beside American monkey texts the Japanese Ape Ratchet has a note of our own,
because there is none in English.

The disc images are never changed. The port reads the few files from the other image while the game plays, so the drive with it has to stay connected. When it goes on after a stop,
it uses the choices of that start by itself, so the second image has to be there. New choices count from the next start.
Files of mods lie over what these settings take from the second disc, and the log names the first ten that both have.

With the European or the Japanese disc in the game itself, these settings do nothing. They stay in the file for the next time with the American one. Only the image behind `jp_disc` can still be of
use with the European disc, for the mods of the next part.

## Something from the Japanese disc for a mod

The Japanese disc has files that the others do not have, for example places that were left out of them. A mod can use those without bringing them: it names them, and the port takes them from **your own**
image of the Japanese disc. In the launcher you choose the image on the page of the mod. Without the launcher write it into `ae3-port.ini`, under `[game]`: `jp_disc = D:\Games\my japanese disc.iso`. That works with the American and with the European disc in the game. With the Japanese one everything is there already.

- Without such a mod the port does not open the second image. `jp_disc` alone changes nothing.
- Without the image the game starts all the same. The mod goes without these files or, if it cannot do without them, it is left out, and the launcher and the log say why.
- The image should lie on a drive of this PC, and has to stay where it is while you play. If its drive goes away, the game waits until it is there again. A start waits at most 10 seconds for it.
- The port goes through the files that a mod wants when it starts. If one of them is damaged, what belongs to it stays away, and the launcher and the log say so. Make the image again from your disc then.
- Regional content set to American only takes back what the table above lists. The mods go on using the image until you switch them off.
- If the settings above take something from the same disc, the port opens its image only once.

[FORMATS.md](mods/FORMATS.md#3-modjson) says how a mod asks for it.

## Checking it

The tests of the program check the parts of this that need no disc. With your own images `regional_tests` reads the real files as well:

```powershell
& build/runtime/regional_tests.exe <American image> <European image> <Japanese image>
```

What no test can tell is how it looks and sounds. After a change play in Saru-mon's Castle, Specter TV Studio, Tomoki City and the secret room of Space-TV Fortress, and look at the Monkepedia: the
pictures, the names, the notes, and both sizes of the monkeys there. For `films` start a new game: the first film comes at once. The opening comes when the title waits.
