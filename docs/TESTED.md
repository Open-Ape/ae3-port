# What was tried in the game, and what was not

State of 23 December 2026, American version of the game.

**One person has played version 0.1.1 for an hour,** without a stop; for 17 minutes of it the game stood in its pause menu. The launcher had brought it from 0.1.0 to 0.1.1, and
they went on from the save of 0.1.0: Kung-Fu Alley, the fight against Monkey Red and Midnight Bay, each to its end, and then the hub with Monkey Mart, the fortune teller and
Super Monkey Throw Stadium. Nobody has looked at the repaired sky of Toytown by hand in 0.1.1 yet.

0.1.1 is 0.1.0 with one function of the game changed, the one that repairs that sky. Nothing else in the game is different, and in the program around it only the number.
This is what a script did with the changed game:

- It repeated the two-hour session that is described below, button by button, once with the old and once with the changed game. All 4,780 steps in the log came
  in the same order, three of them a millionth of a second later and one about a ten-thousandth of a second earlier. All saves at the end were the same, byte for byte,
  and so were the pictures, 457 of them, one for every 15 seconds.
- It repeated the hour that the person has played with 0.1.1, button by button, with the same program. The game opened the same files in the same order, all saves at the
  end were the same, byte for byte, and nothing was wrong in the pictures, one for every 15 seconds.
- It repeated a session in which the sky broke. The sky was right in every picture.
- It went through parts of 20 stages and the hub, once with the old and once with the changed game: 1,472 pictures, all the same.
- It went from 0.1.0 to a trial build of 0.1.1 in the launcher. The new version was offered and started, and no save and no setting changed.

**Everything else on this page was tried with 0.1.0 and earlier builds.** The same person had played 0.1.0, started from the launcher, for almost two
hours in one go: a new game, up to the end of Airplane Squadron, without a stop. Before that they had played earlier builds for a good hour.
A second player has written that they played the first download on a PC of their own, as Yumi, in Toytown among other places. We do not know
yet what PC it is and how far they got, so the tables below count only what they told.

For the tables below, the script used the last build before the first download, with a compiled game that has two corrections less than 0.1.0. Its last run through the whole
story, as Yumi, and the tries with memory cards and items used the joined program that became the first download, and a compiled game with both
corrections.

Three words are used on this page:

- **Person**: somebody played it with a controller or a keyboard.
- **Script**: a program played it (`tools/story`). It presses buttons at random in every part of a stage, and it helps
  itself where a person needs skill: it writes into the game's memory. It stands beside a monkey at once, it counts
  the other monkeys of the stage as caught, and it sets the energy of a boss to its last bit after a while. So a "yes"
  there means: this part starts, runs, ends and leads on to the next one, and nothing stopped. It does not mean that
  every corner of the stage was seen, or that a fight is as hard as on the console.
- **No**: nobody and nothing has tried it in the port.

If something on this page is wrong or something is missing, please tell us: that is what the page is for.

## The story

| Stage | Person | Script, as Yumi | Script, as Kei | Parts that no run has entered |
|---|---|---|---|---|
| First stage (the terrace) (`zero`) | 23 December, to its end | 3 times to its end | 1 time to its end | - |
| Seaside Resort (`seaside`) | 23 December, to its end | 4 times to its end | 7 times to its end | - |
| Hide-n-Seek Forest (`woods`) | 23 December, to its end | 4 times to its end | 1 time to its end | - |
| Saru-mon's Castle (`castle`) | 23 December, to its end | 4 times to its end | 1 time to its end | f |
| Monkey White Battle! (`boss1`) | 23 December, to its end | 3 times to its end | 1 time to its end | - |
| The Big City (`ciscocity`) | 23 December, to its end | 3 times to its end | 2 times to its end | - |
| Specter TV Studio (`studio`) | 23 December, to its end | 3 times to its end | 2 times to its end | - |
| Bootown (`halloween`) | 23 December, to its end | 3 times to its end | 4 times to its end | - |
| Wild West Town (`western`) | 23 December, to its end | 3 times to its end | 3 times to its end | - |
| Monkey Blue Battle! (`boss2`) | 23 December, to its end | 3 times to its end | 2 times to its end | - |
| The Hot Springs (`onsen`) | 23 December, to its end | 3 times to its end | 6 times to its end | - |
| Winterville (`snowfesta`) | 23 December, to its end | 3 times to its end | 1 time to its end | - |
| The Emperor's Castle (`edotown`) | 23 December, to its end | 3 times to its end | 2 times to its end | - |
| Monkey Yellow Battle! (`boss3`) | 23 December, to its end | 3 times to its end | 2 times to its end | - |
| Mount Amazing (`heaven`) | 23 December, to its end | 3 times to its end | 2 times to its end | - |
| Toytown (`toyhouse`) | 23 December, to its end; a part of it as Yumi, by two players | 3 times to its end | 2 times to its end | - |
| Arctic Wonderland (`iceland`) | 23 December, to its end | 3 times to its end | 3 times to its end | - |
| Mirage Town (`arabian`) | 23 December, to its end | 3 times to its end | 4 times to its end | - |
| Monkey Pink Battle! (`boss4`) | 23 December, to its end | 3 times to its end | 3 times to its end | - |
| Eversummer Island (`asia`) | 23 December, to its end | 3 times to its end | 3 times to its end | - |
| Airplane Squadron (`plane`) | 23 December, to its end | 3 times to its end | 3 times to its end | - |
| Kung-Fu Alley (`hong`) | 23 December, to its end, with 0.1.1 | 3 times to its end | 2 times to its end | - |
| Monkey Red Battle! (`boss5`) | 23 December, to its end, with 0.1.1 | 3 times to its end | 3 times to its end | - |
| Midnight Bay (`bay`) | 23 December, to its end, with 0.1.1 | 3 times to its end | 3 times to its end | - |
| Tomoki City (`tomo`) | no | 3 times to its end | 4 times to its end | - |
| Dr. Tomoki Battle! (`boss6`) | no | 3 times to its end | 2 times to its end | - |
| Space-TV Fortress (`space`) | no | 3 times to its end | 3 times to its end | c |
| Specter Battle! (robot in three parts, credits) (`specter1`) | no | 3 times to its end | 3 times to its end | - |
| The last fight, when all monkeys are caught (`specter2`) | no | 2 times to its end | 3 times to its end | - |

## Characters, gadgets, costumes, vehicles

| | Person | Script | Notes |
|---|---|---|---|
| Kei | yes, 22 and 23 December | yes, 23 December: from power-on through both ends in one go, films skipped | |
| Yumi | in Toytown only, by two players | yes, 23 December: from power-on through both ends in one go, with all films | |
| Stun Club, Monkey Net | yes | yes | |
| Monkey Radar, Super Hoop, Slingback Shooter, Water Net, RC Car, Sky Flyer | yes, all of them | yes | The script takes each of them into the hand and uses it on purpose in five stages |
| The seven costumes: Fantasy Knight, Wild West Kid, Miracle Ninja, Genie Dancer, Dragon Kung Fu Fighter, Cyber Ace, Super Monkey | the first five | yes: each worn and used, Cyber Ace once, the others in three stages or more | Most of the finishing moves were not reached |
| Car, robot, boat, tank | yes, all four | yes: gets in, drives, shoots, gets out | |
| Losing a life, energy at zero | not noted | yes | |
| Extra life (a cookie or a jacket at full count) | yes, with the first download too; an earlier build stopped here, which is repaired | yes | |
| All other things that lie in the stages: chips, cookies, ammunition, energy for the costumes | yes, not each noted | yes: every kind taken many times by both characters, with everything full and with everything empty | |
| Game over, and going on afterwards | no | yes | |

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
| The second round after the first end | no | yes: 20 stages visited, with the parts and monkeys that only open then | |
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
| Saving and loading at the desk in the hub | yes | yes: saved at each visit of the hub, more than twenty times in one run; loaded at every start of a script |
| The question about saving before the last stages and after the end | no | yes |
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
| Sound and music | played with sound on one PC | a script cannot hear: only that the sound program runs on without a stop |
| Changing the sound device during the game | no | only the parts' own tests |
| DualSense, keyboard | yes | no |
| Xbox controllers | no | no; only the parts' own tests |
| Other controllers | no | no |
| Vibration | nobody has said yet that it was felt | the game's side of it runs |
| Pulling the controller out during the game | no | yes, without a real one: the game goes on, the player stands still, and moves again when the controller is back |
| GeForce cards | RTX 4090: played; RTX 3050 Ti in a laptop: started, a recorded session gave the same result | RTX 4090 |
| Intel graphics | started on one laptop with an earlier build: too slow at three times the resolution; in a run without a window the pictures piled up until Windows reset the driver, and stayed black. Not tried again since that is repaired | |
| AMD cards | no | no |
| Windows 10 | no | no |

## What is known not to work

- **A slow graphics chip.** An earlier build gave it so much work that Windows reset its driver. Now the work for three pictures at most is on
  its way, and the picture gets coarser if the chip needs too long. That was tried with a fast card and without any, not on a slow chip.
- **Small things in the picture.** Flat pictures can lie up to one point of the game's own resolution too far to the left or too high. The rain in
  one part of Bootown has hard edges. The picture behind some menus is less sharp than the rest.
- Nothing else is known. In all runs of the script that drew a picture, and in the almost three hours that a person played 0.1.0 and 0.1.1, the program did not stop by itself.
  Apart from the sky of Toytown (see below), no other picture that was looked at was wrong. That says little about what is marked "no" above.

## What was wrong, and is repaired

| | Repaired |
|---|---|
| The sky of Toytown turned into blocks of color after the switch that makes it day, but only from a few places: when you look up from the purple steps in the first-person view. Two players have seen it, on two PCs. The cause is a [mistake in the data of the original disc](original-mistakes.md), so the console probably shows it too; we have not checked that on one yet | in 0.1.1 |
| The game stopped at the fortune teller, and when an extra life was picked up | before 0.1.0 |

## How much of the game has run

Every function of the game is watched until it is called for the first time (`--coverage`, see `runtime/README.md`).
All runs of the script and the recorded sessions of a person together:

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
