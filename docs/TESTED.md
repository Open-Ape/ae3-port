# Ape Escape 3 playtest results

30 December 2026. Unless a row names another disc, it covers the American release.
See [European and Japanese results](#the-european-and-the-japanese-version) for those discs.

## Windows playthroughs

The two longest player reports cover earlier releases. Both players used Windows 11 and a DualSense.
Neither reported a crash during the sessions below.

**Yumi, both endings.** On 23 December a player caught all 449 monkeys, including the eight secret
ones. The save screen shows 442. The run took 6 hours and 15 minutes over nine launches on a
Ryzen 7 9800X3D and GeForce RTX 5070 Ti, in fullscreen 16:9. The player used 0.1.0 for the first
round and most of the second, then 0.1.1 for the last fight, second ending and secret monkeys.
These figures come from the player's report and session logs.

**Kei, first ending.** A second player used a GeForce RTX 4090. They had also spent about an hour
on earlier builds before starting this run.

- **0.1.0, almost two hours.** From a new game to the end of Airplane Squadron.
- **0.1.1, one hour including 17 minutes paused.** Kung-Fu Alley, Monkey Red, Midnight Bay, then
  Monkey Mart, the fortune teller and Super Monkey Throw Stadium.
- **0.1.2, 81 minutes on 25 December.** Tomoki City, Dr. Tomoki, Space-TV Fortress and Specter,
  then the credits and the hub. After a game over in the fortress, the player continued and
  replayed the stage. The log shows no dropped frames or audio gaps. The port repeated a short
  audio segment five times when the game ran late.
- **0.1.4 test build, 30 December.** Full screen at 240 fps with Detail at 4x and *See farther* set
  to **Full detail**. With mods off, about 12 minutes. A new game through Seaside Resort,
  Hide-n-Seek Forest, Saru-mon's Castle and Monkey White, then Tomoki City and Eversummer Island
  from a finished save. With New Game Plus on, more than 12 minutes. The raft to the fishing village
  and back, the vent tunnel to the factory in Tomoki City, and the tank in Winterville. The game
  never paused. The longest step took 27 milliseconds.

## Integrated graphics

On 0.1.1 a player with a 10th-generation Core i5, 16 GB of RAM and a PS4 controller over Bluetooth
reported stuttering in menus and cutscenes at PS2 resolution. Another player with Intel HD Graphics
620 and 8 GB of RAM reported that movies played well but gameplay was too slow.

Version 0.1.2 changed how the PC handles frames. The compiled game code matched 0.1.1 byte for byte.
We have no follow-up from those two PCs. A script ran the following comparisons on 0.1.2.

- It repeated all three sessions as Kei, button by button, at the resolution of the console. The game opened the same files in the same order, and all saves at the end were the
  same, byte for byte.
- It compared 457 pictures of the first session with those of 0.1.1, one for every 15 seconds, at three times the resolution. 418 are the same, point for point, and 15 differ by too little to see. In the other 24, from cutscenes, a boss fight and the pause menu, the edges are finer than before, because the picture no longer goes through the memory at the console's resolution. All 24 were looked at and nothing was wrong.
- It played the first eight minutes at the game's own speed on the built-in graphics of two PCs, a Core i7 of the 11th generation and a Core Ultra 5, at the resolution of the
  console and on a 60 Hz screen, with 0.1.1 and with 0.1.2. With 0.1.1, 1,420 of 27,740 pictures never reached the screen on the Core Ultra 5 and 430 of 27,797 on the Core i7, most of them in the first long cutscene, which ran at 62 and 66 % of its speed; the sound had 101 and 98 gaps. With 0.1.2 it was 92 of 28,552 and 49 of 28,626, none of them in that cutscene, which ran at full speed, and the sound had no gap.
- It played the 25 heaviest seconds of 16 stages and of the hub on the Core i7, which had to do with 4 of its 16 processors and half of their time, as a stand-in for a much older PC.
  With 0.1.1, 15 of the 17 places ran at full speed, 3,041 of 24,480 pictures never reached the screen, and the sound had 79 gaps. With 0.1.2 all 17 ran at full speed, 32 pictures never reached the screen, and the sound had no gap.

0.1.1 is 0.1.0 with one function of the game changed, the one that repairs the sky of Toytown. Nothing else in the game is different, and in the program around it only the number.
This is what a script did with the changed game:

- It repeated the two-hour session as Kei, button by button, once with the old and once with the changed game. All 4,780 steps in the log came
  in the same order, three of them a millionth of a second later and one about a ten-thousandth of a second earlier. All saves at the end were the same, byte for byte,
  and so were the pictures, 457 of them, one for every 15 seconds.
- It repeated the hour as Kei with 0.1.1, button by button, with the same program. The game opened the same files in the same order, all saves at the
  end were the same, byte for byte, and nothing was wrong in the pictures, one for every 15 seconds.
- It repeated a session in which the sky broke. The sky was right in every picture.
- It went through parts of 20 stages and the hub, once with the old and once with the changed game: 1,472 pictures, all the same.
- It went from 0.1.0 to a trial build of 0.1.1 in the launcher. The new version was offered and started, and no save and no setting changed.

## Reading the test results

**Person** means someone played with a controller or keyboard. **Script** means a program drove
the game. Some tests replay real inputs. The stage tests in `tools/story` can also move the player
next to a monkey, mark the other catches complete or lower a boss's health. Those runs can catch
a broken exit without telling us whether the fight feels right. **No** means we have no test for it.

The earliest stage tests used a pre-release build missing two fixes from 0.1.0. The last full Yumi
run and the card and item checks used both fixes. Later sections name the version under test.

## The European and the Japanese version

They are new in 0.1.3. **A person has played both, for three quarters of an hour in all, but nobody has played either of them from a new game to the end yet.** It was the person who
has finished the story as Kei, on 27 December, on the same PC and with builds of 0.1.3, each version with its own disc. Three times they went on from a finished save that the script
had made, and once they began a new game:

- **European, 22 minutes, in English:** Tomoki City as a time attack, to its end; a look into the four shops; 14 minutes of Airplane Squadron in free play, left before its end; saved in the hub.
- **European, 3 minutes, in English, from a new game:** the first lesson, and Seaside Resort to its end; saved, then the first steps into Hide-N-Seek Forest.
- **Japanese, 8 minutes:** Tomoki City in free play, left before its end. Nothing was saved.
- **Japanese, 12 minutes:** Tomoki City and Bootown, both to their ends, and saved.

By the logs the game never stopped, and at most one picture in 9,000 came late. Of the new settings the steady camera at the start of a stage was on in all four sessions, the shorter
waits in the hub and at the seaside in the two later ones, and the shorter waits in the space station, where none of these sessions went.

The script has played each of them three times from a new game with an empty memory card: all 21 stages, all eight boss fights,
both ends, and then into the survival mode. The first time was as Yumi with all films, the other two without films: as Kei, and in the European version once more as Yumi. The American
version did the same as Yumi and as Kei, for comparison.

| | American | European | Japanese |
|---|---|---|---|
| Time in the game, as Yumi with films | 91 minutes | 94 minutes | 106 minutes |
| Time in the game, as Kei without films | 82 minutes | 86 minutes | 91 and 97 minutes |
| Time in the game, as Yumi without films | - | 98 minutes | - |
| Stages and fights in the same order | yes | yes | yes |
| Monkeys at the end, by the game's own count | 441 | 441 | 441 |
| Stopped before its end | no | no | no |

The script presses its buttons at random, so the runs are not equally long. It counts most monkeys as caught by itself, see below. (One more run of the European version ended in Tomoki
City by a mistake of the script, which wrote to a wrong place in the memory. The script is corrected; its next run went through.)

- **Films:** the long film after Monkey White Battle! ran for its 162 seconds in both. The first film of the story was skipped.
- **Pictures** were taken every ten or twelve seconds. Not all of them were looked at. In those that were, the texts could be read, the Japanese ones too.
- **Languages:** the script went through the European version in English. The choice of the language is there and French was chosen in a trial; nobody has gone through the game in French,
  German, Spanish or Italian.
- **Saves:** each version writes into a folder of its own, and saved and loaded there. With an earlier build of 0.1.3 all three used the same card, and none changed a save of another.
- **Beside the story, both versions:** each gadget and costume in three stages, the vehicles in two, 19 stages of the second round, time attack and free play in one stage
  each, and a controller that is pulled out and comes back. In the hub, each for a minute or two: the four shops, with goods bought and sold out, the gallery, the home theater,
  the fortune teller, and the throwing and the fighting game with one and with two players. Not reached: Simian Cinema with a film, and the film studio behind it.
- In Mesal Gear Solid the script played in the second of its ten parts, entered directly, with all three, and with the European version also on the way back into the first one.
- **Sound:** a person has played both with sound, see above. By the logs the sound had two gaps in the 22 minutes of the European version, and one in the 8 minutes of the Japanese one.

## New in 0.1.3 for the American version

| | Person | Script and tests |
|---|---|---|
| All new settings off | no | the story from a new game through both ends, see above. The three sessions that a person has played with 0.1.0, 0.1.1 and 0.1.2, four hours and a quarter together, were repeated button by button: each time the saves at the end were the ones of that person, byte for byte. With an earlier build of 0.1.3 the first eight minutes of one of them gave the same sound and the same 48 pictures as 0.1.2 |
| Voices, conversations, monkeys and texts from another disc | yes, in 0.1.4 | tests of the program, which read the real files of all three discs, and short runs |
| Steady camera at the start of a stage (`steady_intro`) | yes | short runs |
| Shorter waits (`quick_station`, `quick_transitions`) | yes, at the TV Station and seaside | short runs: on the way into the TV Station the same picture stood for 10 fields instead of 18, at the seaside for 3 instead of 5. Nobody has gone through the story with them |
| Kei's jacket fix (`kei_jacket`) | yes, in a test build of 0.1.4 | The Japanese model is left alone. Tests cover the front hem, undershirt and jeans. A few poses can still clip. |

## New in 0.1.4, including the port's menu, buttons, picture and speeds

Version 0.1.4 changed how the port reads controllers. Earlier controller reports only cover
their respective versions. A player opened the menu with a DualSense connected. The log
doesn't tell us which button they pressed.

| | Person | Script and tests |
|---|---|---|
| See farther (`see_farther`) | Full detail (yes) | Original (PS2) is the default. Flower boxes appear sooner at Seaside Resort. In a US recording at 60 and 240 fps, the player, random values sampled each step, catches, area loads and cards matched. Drawing memory and some sound samples differed. Monkeys can appear up to twice as far away, including in saved pictures. Some rooms show little change. |
| Frames per second | yes, 240 and the screen setting | With *As on the PS2*, the first 2,500 fields on each disc matched the earlier program in memory, sound and five pictures. The usual setting of 60 runs at 59.94 steps a second on all three discs, even with a settings file from 0.1.3. Runs at 60 and 240 matched in memory, sound, saves and the sampled pictures at whole steps. The extra pictures in between were checked separately |
| Questions before the game and after a stop | no | On a hidden Windows desktop a simulated controller moved the choice both ways, answered Yes and No, and closed a message. Holding Cross through the next question did not answer it. The physical controller path through these questions and the Steam Deck are unconfirmed |
| Nothing changed in the menu, with *As on the PS2* | no | the first 30 seconds with each of the three discs, and the first eight minutes of a session that a person has played: memory, sound, pictures and saves as with the version before, byte for byte. The same with other colors, buttons and speeds, and with the menu opened 60 times on the way |
| The menu itself | yes, with a DualSense connected. The log does not identify the menu button | in the game with each disc, in a window that no screen showed, a made-up controller went through every page, changed every value and put it back, 740 presses. The game heard none of them but the two sticks that open the menu. Also while a controller goes, while the graphics card is lost, and after going on from an earlier start |
| Controllers, layouts and two players | DualSense, one player | simulated devices for the other cases |
| A controller that Steam or DS4Windows shows a second time | no | only made-up ones |
| Smoother ground, colors, detail, the look of an old television | no | pictures of each in a stage by the sea were looked at. On a GeForce RTX 4090 |
| Slower and faster | no | in the window the game reached 25, 50, 75 and 200 percent. How much faster it gets depends on the PC. How it sounds was calculated and not heard |
| Large letters in the menu | no | pictures of every page were looked at, up to three times as large |

## The story

| Stage | Person | Script, as Yumi | Script, as Kei | Parts that no run has entered |
|---|---|---|---|---|
| First stage (the terrace) (`zero`) | to its end, as Kei and as Yumi | 3 times to its end | 1 time to its end | - |
| Seaside Resort (`seaside`) | to its end, as Kei and as Yumi | 4 times to its end | 7 times to its end | - |
| Hide-n-Seek Forest (`woods`) | to its end, as Kei and as Yumi | 4 times to its end | 1 time to its end | - |
| Saru-mon's Castle (`castle`) | to its end, as Kei and as Yumi | 4 times to its end | 1 time to its end | - |
| Monkey White Battle! (`boss1`) | to its end, as Kei and as Yumi | 3 times to its end | 1 time to its end | - |
| The Big City (`ciscocity`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Specter TV Studio (`studio`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Bootown (`halloween`) | to its end, as Kei and as Yumi | 3 times to its end | 4 times to its end | - |
| Wild West Town (`western`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| Monkey Blue Battle! (`boss2`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| The Hot Springs (`onsen`) | to its end, as Kei and as Yumi | 3 times to its end | 6 times to its end | - |
| Winterville (`snowfesta`) | to its end, as Kei and as Yumi | 3 times to its end | 1 time to its end | - |
| The Emperor's Castle (`edotown`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Monkey Yellow Battle! (`boss3`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Mount Amazing (`heaven`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Toytown (`toyhouse`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Arctic Wonderland (`iceland`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| Mirage Town (`arabian`) | to its end, as Kei and as Yumi | 3 times to its end | 4 times to its end | - |
| Monkey Pink Battle! (`boss4`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| Eversummer Island (`asia`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| Airplane Squadron (`plane`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| Kung-Fu Alley (`hong`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Monkey Red Battle! (`boss5`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| Midnight Bay (`bay`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| Tomoki City (`tomo`) | to its end, as Kei and as Yumi | 3 times to its end | 4 times to its end | - |
| Dr. Tomoki Battle! (`boss6`) | to its end, as Kei and as Yumi | 3 times to its end | 2 times to its end | - |
| Space-TV Fortress (`space`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | c |
| Specter Battle! (robot in three parts, credits) (`specter1`) | to its end, as Kei and as Yumi | 3 times to its end | 3 times to its end | - |
| The last fight, when all monkeys are caught (`specter2`) | to its end, as Yumi | 2 times to its end | 3 times to its end | - |

## Characters, gadgets, costumes, vehicles

| | Person | Script | Notes |
|---|---|---|---|
| Kei | yes, 22 to 25 December: from a new game through the first end | yes, 23 December: from power-on through both ends in one go, films skipped | |
| Yumi | yes, 23 December: from a new game through both ends | yes, 23 December: from power-on through both ends in one go, with all films | |
| Stun Club, Monkey Net | yes | yes | |
| Monkey Radar, Super Hoop, Slingback Shooter, Water Net, RC Car, Sky Flyer | yes, all of them | yes | The script takes each of them into the hand and uses it on purpose in five stages |
| The seven costumes: Fantasy Knight, Wild West Kid, Miracle Ninja, Genie Dancer, Dragon Kung Fu Fighter, Cyber Ace, Super Monkey | yes, all seven; the last two by the logs of the player | yes: each worn and used, Cyber Ace once, the others in three stages or more | Most of the finishing moves were not reached |
| Car, robot, boat, tank | yes, all four | yes: gets in, drives, shoots, gets out | |
| Losing a life, energy at zero | yes, with 0.1.2 | yes | |
| Extra life (a cookie or a jacket at full count) | yes, with the first download too; an earlier build stopped here, which is repaired | yes | |
| All other things that lie in the stages: chips, cookies, ammunition, energy for the costumes | yes, not each noted | yes: every kind taken many times by both characters, with everything full and with everything empty | |
| Game over, and going on afterwards | yes, with 0.1.2 | yes | |

## Hub, menus, shops, beside the story

| | Person | Script | Notes |
|---|---|---|---|
| Title menu: Start, Continue, Option | yes | yes, all three | |
| Choice of the character, the player's name | yes | yes, both characters | |
| Warp pad, Data Desk, and the talks in the hub | yes | yes | |
| Rooms where a new gadget or costume is tried | those of the stages above | yes, each at its first time | |
| Pause menu, choice of gadgets, options | yes, some of it | yes, at random | Not every option was changed on purpose |
| Monkey Mart, Hobby shop, Book shop, Music shop | Monkey Mart: goods bought | yes, all four: goods bought, turned down and sold out | |
| Monkepedia, photos, Home theater | Monkepedia | yes, at random | Not every page was opened |
| Fortune Zone: today's fortune, Apeology, love-life Apeology | today's fortune and Apeology, with 0.1.1 | yes, all three | |
| Simian Cinema: watching the monkeys' films, Monkey Movie Studio | no | films watched; in the studio a film opened, changed, played back and saved, at random | The studio was opened by hand (its film comes later in the story). The screens for cameras, actors, sounds and spoken words were hardly reached |
| Mesal Gear Solid | no | nine of its ten parts with the last duel, each entered directly, at random; game over | Never played from its start to its end |
| Super Monkey Throw Stadium | yes, one player, with 0.1.1 | 12,000 fields at random, with two controllers | No match was won on purpose |
| The fighting game with the monkeys | no | 12,000 fields at random, with two controllers | |
| Time attack | no | one stage to its end: new record, gold | |
| Free play | no | one stage | |
| The second round after the first end | yes, as Yumi: all 20 stages, with the 81 monkeys that only come then, and the eight secret ones | yes: 20 stages visited, with the parts and monkeys that only open then | |
| Survival mode, open after the second end | no | the first three stages | |
| Demos that the title starts when nobody presses anything | no | yes | |

## Two players

| | Person | Script |
|---|---|---|
| Second controller in the mini games | no | yes, both controllers at random, in the throwing and in the fighting game |
| A second controller that is connected during the game | no | no |

## Saving, and going on after a stop

| | Person | Script |
|---|---|---|
| Saving and loading at the desk in the hub | yes; the saves of 0.1.0 went on in 0.1.1, on both PCs, and in 0.1.2, on one of them | yes: saved at each visit of the hub, more than twenty times in one run; loaded at every start of a script |
| The question about saving before the last stages and after the end | after both ends as Yumi, after the first as Kei | yes |
| Old saves of the console (.psu, .max, .cbs) | no | reading them is checked by the parts' own tests, not in the game |
| A full card | no | yes: the game says that there is not enough free space |
| Damaged saves | no | yes: the game shows them as empty places |
| A card that is taken out during the game: its folder goes away before a save, or in the middle of it | no | yes: the game says that there is no card, or that the save failed. When the card is back, the old save is whole and the next save works |
| Another program that holds the files of the card, or a folder in which nothing can be written | no | yes: the game says "Save failed!". The old save is whole, and the next save works |
| Going on after a stop, also when the game was saved in between | no | yes: stopped on purpose or ended by force, up to five times one after the other. At the end the memory card was the same, byte for byte, as after a run without a break |

## Films, sound, controllers, graphics cards

| | Person | Script |
|---|---|---|
| Films of the story, to their end | yes, those of the stages above | yes, all of the story, with the credits of both ends |
| Films of the story, skipped with START | not noted | yes |
| Sound and music | played with sound on two PCs | a script cannot hear: only that the sound program runs on without a stop |
| Changing the sound device during the game | no | only the parts' own tests |
| DualSense, keyboard | yes | no |
| PS4 controller | yes, over Bluetooth, with 0.1.1 | no |
| Xbox controllers | no | no; only the parts' own tests |
| Nintendo Switch 2 Pro Controller, by USB | new in 0.1.3. The person who has added it has tried it with a real one on Windows 11, in the game too | only the parts' own tests |
| Other controllers | no | no |
| Vibration | with the download nobody has said yet that it was felt. With the Switch 2 Pro Controller it was checked by the person who has added that one | the game's side of it runs |
| Disconnecting a controller during play | no | In an earlier US simulation, play continued and the character stood still until reconnection. Scripts also simulated disconnects on both other discs in 0.1.3. In 0.1.4, the port pauses if Player 1's controller disconnects within a minute of use. |
| Full screen, widescreen (16:9) | yes, the whole game as Yumi | only the parts' own tests |
| GeForce cards | RTX 5070 Ti and RTX 4090: played; RTX 3050 Ti in a laptop: started, a recorded session gave the same result | RTX 4090 |
| Intel graphics | 0.1.1 on a Core i5 of the 10th generation: playable, with stutter in cutscenes and menus; on HD Graphics 620: far too slow. 0.1.2 not yet | 0.1.2 on the UHD Graphics of a Core i7 of the 11th generation and on a Core Ultra 5: see above |
| AMD cards | no | no |
| Windows 10 | no | no |
| Linux | [A player](https://github.com/Open-Ape/ae3-port/issues/2) reported that 0.1.3 opened | 0.1.3 in a virtual PC, without a graphics card and without a controller. With GE-Proton11-19 all three discs reach their title screens, and a recorded session of 39 minutes ended with the same saves as on Windows. It also starts with GE-Proton 10-34 and 11-20, with builds of Proton 9.0-4, 10.0-4 and 11.0-3 and with Wine 9.0, 10.0 and 11.23, and through umu-run. Speed, sound, controllers, full screen, a Steam Deck: nothing is known yet |

## Mods

The port comes with New Game Plus, Modern camera and Cheats. The three examples below come with the kit for mod makers.
The table covers tests on Windows 11 with a GeForce RTX 4090.

| | Person | Script and tests |
|---|---|---|
| No mod switched on, with *As on the PS2* | no | the first 40 to 50 seconds with each of the three discs, and the first eight and a half minutes of a session that a person has played: memory, sound, pictures and saves are the same as with the program from before the mods, byte for byte |
| Another picture: `arrow-cursor` | no | seen beside the first question of the game, with each of the three discs |
| Other numbers: `higher-jumps` | no | with the American disc a jump that is 12.4 high became 18.2, 24.5 and 37.7 high with the three settings. With each disc three and a half minutes of a recorded start ran without a stop, and the jumps were higher |
| Another function: `more-chips` | no | with the American disc the first two chips of a recorded session counted 10 instead of 2. With the other two discs the mod ran up to the first stage |
| Each of these three for longer | no | with the American disc the first eight and a half minutes of the recorded session again, with each of them alone: no stop. With `more-chips` that went through the first two stages into the third |
| A script for a stage, as in the guide for makers | no | the fog at the seaside was seen with each of the three discs. With mistakes in the script the game went on, and the log named the script, the line and the reason |
| A mod with a mistake in it | no | many made-up ones: each gives a sentence, and the game starts without it. If the program code of a mod makes the game stop, the log names the mod, its function and what has called it |
| The three mods that come with the port | New Game Plus and Modern camera | checks of the order and switches, of the Mods page in F1 with and without the Japanese disc, and of which saves and best times a mode uses |
| New Game Plus | all four restored rooms with the American and Japanese discs | An earlier build of 0.1.4 had 361 separate visits with prepared saves and comparisons against ordinary play. 105 American, 105 European, 123 Japanese and 28 American with the Japanese disc. These cover the story in parts. Later assisted tests covered the tunnel exit, the forest crew and four village catches. |
| Ordinary New Game with New Game Plus switched on | no | In an earlier build of 0.1.4 on the three discs, 389 pictures, 33 snapshots of game values, the controls and recorded sound matched the runs with mods off. The contents of memory as a whole differed. |
| Upgrade and recovery | no | Windows tests of the upgrade from 0.1.3, returning to 0.1.3 after a stop, and accepting and declining recovery in 0.1.4. The tests used copies of saves. |
| Choosing mods with a controller | no | on all three discs, a simulated controller switched on a test build of New Game Plus, chose gadgets and morphs and confirmed a restart. The new recording named the mod and the choice |
| The full story with New Game Plus, Modern camera and Cheats together | no | no |
| Mod kit | no | Earlier checks used a folder with spaces and the letter ü. On Windows with the American disc, an offline check of [chapter 3](mods/README.md#3-a-number) found the speed value, checked and zipped `faster-run`, and rejected a wrong `was` value. It did not play the mod. |

### Monkey Blue's music in New Game Plus

With **A livelier world** on, a controller replay from a prepared save went
from the Level Gate through the catch in Free Play. We waited three minutes
before using the net. The recording repeats from the song's own loop point
and the music ends with the win. We also checked the switch in the story
and Time Attack, retried from the bike and paused during the change.
The checks used both heroes and all three discs across separate runs.
We checked the earlier music cue against Blue's challenge on the American,
British English and Japanese recordings. In US Free Play we tried skipping
before and after the line. The music continued through the countdown and
the first shots without starting over.

### New Game Plus encounter checks in 0.1.4

These are assisted tests on disposable saves. A player also visited all four restored rooms.
The checks below focus on specific encounters after the earlier 361 visits.

A later check used the same recorded inputs to start all 28 Time Attack stages
with New Game Plus on and with all mods off. The prepared American save had
already cleared the second round. Every race kept its original target.
In a separate run from Continue, Kei finished Hide-n-Seek Forest by catching two
original monkeys and two crew members. The same inputs at 60, 120 and 240 fps
saved the same time of 52.86 seconds. Loading that file brought back the same
293 story catches. Assisted trips also checked all 17 extra monkeys in Time
Attack and Free Play. We haven't played every route by hand on every disc.

A follow-up used controller input from the title to try the Gallery in seven
languages, including Japanese with reading aids. The American Yumi run
also reached the slot machines in Airplane Squadron and the ramp in
Midnight Bay. In Free Play, Yumi broke the hut wall and caught the diver
in the water. The castle outfit, studio globe and Aki's call used prepared
starts or switches. The corner of the ship and a post by the hut can still
get in the way of the camera. We haven't checked every angle or line of text.

- **Seaside Resort.** With the player standing at the altar, the bride waited nearby and looked
  around. She ran back when the player moved. The earlier build moved her in a standing pose.
  Both Kei and Yumi could provoke her again.
- **Mirage Town.** On each disc, the captain signaled, defended his post and could be caught
  in midair. On the Japanese disc, a controller
  script retrieved a dropped net, caught the captain and took the boat back.
- **Eversummer Island.** Catching the monkey in the sand first or last gave the same result.
  All four catches survived a save and reload.
- **Tomoki City.** The player could leave the vent tunnel in either direction after catching
  the rider. The normal exit still led to Dr. Tomoki.

After the switch changes, we tested Tomoki City with the American disc and the
Japanese room files. Each run began at the title screen and used recorded controller
inputs to go through Continue and the level gate. Kei in Time Attack, Kei in the
normal stage, Yumi and Yumi after a save and reload each made two round trips
between the highway and factory through the tunnel. Yumi's first save came
from an earlier assisted test. We used no help with movement or doors on these trips.

Both heroes tried the switch with a full and an empty gauge. The bottle refilled
the empty gauge. Waiting between the fans past the end of the timer was safe.
The switch without Cyber Ace unlocked was checked in code only. We haven't
repeated these full controller trips on the European and Japanese discs.

## What is known not to work

- **A PC that is too slow** shows fewer pictures, and in the end the game slows down. The picture gets coarser by itself if the graphics card or chip needs too long, but not
  below the resolution of the console. With 4 of its 16 processors and a third of their time the Core i7 above still kept 99.6 % of the game's speed in the first eight minutes, without a gap in the sound; 487 of 28,391 pictures never reached the screen.
- **Switching versions.** Close one version before starting the other. Tests of the 0.1.3 and 0.1.4 folder locks showed that
  both versions can claim the same new save folder if the paths differ only in capitalization. Use the same spelling in both versions.
- **Brief flicker.** Blue handprints on the crates at the entrance to Eversummer Island can flicker with Smoother ground
  off and See farther set to Original (PS2). A dark spot can flash below Yumi's backpack in Specter TV Studio.
  We also saw both effects in 0.1.3.
- **Small things in the picture.** Flat pictures can lie up to one point of the game's own resolution too far to the left or too high. The rain in
  one part of Bootown has hard edges. The picture behind some menus is less sharp than the rest.
- **Some versions of Wine on Linux.** Proton 8 and Wine 11.20 cannot start the port, which says so in one sentence, and after its source Wine 11.18 to 11.21 cannot either. Proton 9, 10 and 11 can.
  Plain Wine 10.0 starts the main program in 0.1.3 on Linux, but the helper `ae3-port-wine.exe` fails when needed. Wine loads it at 0x32020000 and tries to run it at 0x2147E0.
  Plain Wine 9.0 starts the same helper. [Proton 10 includes the loader fix](https://github.com/ValveSoftware/wine/commit/641b0204b5fe17d5e2f5695f4abd41d2c5b2c1cb).
- **Kei's jacket fix.** This option reduces clipping on the US and European models.
  Dark fabric can still show under the hem when Kei twists. The Japanese model is unchanged.

## What was wrong, and is repaired

| | Repaired |
|---|---|
| On copies of saves, an oversized write to a full memory card left a partial save in 0.1.3. An older write could also overwrite newer progress. | In the same tests, 0.1.4 kept the complete save on the full card and rejected the outdated write. |
| On PCs without a separate graphics card sound and picture stuttered, mostly in cutscenes and menus: the processor waited for the graphics chip many times for each picture, and on a 60 Hz screen one late picture cost the ones after it as well | in 0.1.2. The two players who had reported it have not looked again yet |
| In some cutscenes, and behind the pause menu, a line at the right or lower edge of the picture was dark or had colors from the other side | in 0.1.2 |
| The sky of Toytown turned into blocks of color after the switch that makes it day, but only from a few places: when you look up from the purple steps in the first-person view. Two players have seen it, on two PCs. The cause is a [mistake in the data of the original disc](original-mistakes.md), so the console probably shows it too; we have not checked that on one yet | in 0.1.1. The player who had reported it has looked again: the sky is right |
| The game stopped at the fortune teller, and when an extra life was picked up | before 0.1.0 |

## How much of the game has run

Every function of the game is watched until it is called for the first time (`--coverage`, see `runtime/README.md`).
All runs of the script and the first two sessions as Kei together. The third one, and the game that a person has finished as Yumi, are not counted in:

| Area | have run | never | share |
|---|---|---|---|
| enemies | 2128 | 2096 | 50.4 % |
| objects | 1593 | 862 | 64.9 % |
| bosses | 1191 | 586 | 67.0 % |
| tables | 518 | 441 | 54.0 % |
| player | 1350 | 400 | 77.1 % |
| text | 541 | 311 | 63.5 % |
| models | 921 | 307 | 75.0 % |
| monkeys | 998 | 302 | 76.8 % |
| film studio | 326 | 290 | 52.9 % |
| mini game Mesal Gear Solid | 543 | 281 | 65.9 % |
| debug | 127 | 259 | 32.9 % |
| menus | 861 | 255 | 77.2 % |
| effects | 364 | 205 | 64.0 % |
| sound | 384 | 204 | 65.3 % |
| game | 465 | 160 | 74.4 % |
| screen | 394 | 159 | 71.2 % |
| system | 291 | 148 | 66.3 % |
| collision | 208 | 134 | 60.8 % |
| scripts | 431 | 132 | 76.6 % |
| files | 269 | 126 | 68.1 % |
| the other mini games | 169 | 85 | 66.5 % |
| camera | 137 | 83 | 62.3 % |
| demos | 156 | 79 | 66.4 % |
| gadgets | 379 | 69 | 84.6 % |
| vehicles | 193 | 60 | 76.3 % |
| movies | 99 | 49 | 66.9 % |
| fortune | 104 | 28 | 78.8 % |
| libraries of the console | 1441 | 2324 | 38.3 % |
| **the game without the libraries** | 15140 | 8111 | 65.1 % |

What never ran, the most important of it:

| What | Functions that never ran |
|---|---|
| Enemies: the one with the drill, the elephant, the flying ones and others have done only a part of what they can do. Many of these functions are tiny | 2,096 of 4,224 |
| Film studio: the screens for the cameras, the actors, the sound effects, the spoken words and the audition | 290 of 616 |
| Mesal Gear Solid: the end of the last duel, aiming and leaning on walls, its own screen for saving | 281 of 824 |
| The other mini games: winning, records, a good part of their title and option screens | 85 of 254 |
| Bosses: some of their attacks, and what they do when they are hit in a certain way | 586 of 1,777 |
| Monkeys: stealing a gadget and using it, some weapons, some ways of hiding | 302 of 1,300 |
| The player: finishing moves of the costumes, some ways of falling, pushing and swimming | 400 of 1,750 |
| Monkepedia and gallery: some pages | 62 of 153 |
| Moving cars in the stages | 37 of 39 |

Some of these can never run in the finished game. About 500 belong to the developers' own menus and displays. Nearly
100 more belong to objects that none of the 168 stage scripts makes: things to drag, and three kinds of cameras.
