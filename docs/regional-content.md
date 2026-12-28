# The American, the European and the Japanese version

The port runs three versions of Ape Escape 3. **One disc image is enough, and it can be any of the three.** The port looks at the disc and plays the version that is on
it. You never need a second image. Other versions, such as the Korean one (SCKA-20062), do not run.

| | American | European | Japanese |
|---|---|---|---|
| Number on the box | SCUS-97501 | SCES-53642 | SCPS-15096 |
| Size of the image, in bytes | 2,174,091,264 | 3,947,397,120 | 2,221,244,416 |
| Languages | English | English, French, German, Spanish and Italian. The game asks at its start | Japanese |
| Pictures a second | 59.94 | 50 | 59.94 |
| Lines of the picture at the resolution of the console | 448 | 512 | 448 |
| Its folder on the memory card | `BASCUS-97501-0` | `BESCES-53642-0` | `BISCPS-15096-0` |

## What the versions are like

**The European version** is the one for European televisions of its time. It shows 50 pictures a second and has more lines, its films have 25 pictures a second, and the port keeps all of that. A
screen that shows 60 pictures a second cannot spread 50 evenly; one that you can set to 50 or 100 can.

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

With the American disc, and only there, you can take a few things from the European or the Japanese disc, if you own that one as well. All of it is off at first, and then the port never opens a
second image. The [launcher](https://github.com/Open-Ape/open-ape), from its version 0.1.1 on, has a page for it, *Settings*, *Regional content*. Without the launcher, write it into `ae3-port.ini`, under `[game]`:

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

With the European or the Japanese disc in the game itself, these settings do nothing. They stay in the file for the next time with the American one.

## Checking it

The tests of the program check the parts of this that need no disc. With your own images `regional_tests` reads the real files as well:

```powershell
& build/runtime/regional_tests.exe <American image> <European image> <Japanese image>
```

What no test can tell is how it looks and sounds. After a change play in Saru-mon's Castle, Specter TV Studio, Tomoki City and the secret room of Space-TV Fortress, and look at the Monkepedia: the
pictures, the names, the notes, and both sizes of the monkeys there. For `films` start a new game: the first film comes at once. The opening comes when the title waits.
