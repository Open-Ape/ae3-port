# tools/story

A script that plays Ape Escape 3 in the port, from power-on to the credits, to find out where the program stops. It needs Windows, Python 3.9 or newer, a built `ae3-port.exe`, your own disc and
the game made from it by `tools/gamebuild`. Nothing here is part of the program that a player gets.

    set AE3_EXE=<build>/ae3-port.exe
    set AE3_DISC=<your disc>.iso
    set AE3_IMAGE=<folder with game.elf and game.json>
    set AE3_OUT=<folder for the runs>
    python story.py first                          power-on, empty memory card, Yumi, to the end and beyond
    python story.py second kei=1 skip=1 play=60    the same with Kei, films skipped, one second at random in each part
    python story.py third file=0 cards=<folder>    from the newest save of these memory cards (a copy is used)

Each run gets a folder with `story.txt` (what happened and when), `run.log` (the program's own log), `buttons.txt` (everything that was pressed and written: `ae3-port --input` repeats the run
to the cycle), `coverage.txt`, `speed.txt`, the memory cards as they were and as they are, and pictures. These files hold parts of the game: keep them to yourself.

No window appears and nothing can be heard. The program runs with the lowest priority, five to ten times as fast as the console on a PC of 2023. The whole way takes about 45 minutes.

## What it does

| | |
|---|---|
| In every part of a stage | presses buttons at random for a while (`play=<fields>`), rides what can be ridden, and with `fight=1` strikes at the enemies. Then it goes on through the doors |
| The monkeys | It counts all but one as caught, by writing into memory, stands beside the last one and catches it with the net, as a player does. So the stage ends in the usual way |
| Bosses | fights with the club; after some 40 seconds the energy is set to its last bit, and a real hit ends it. The robots of the last stages want more: see `boss()` |
| Between the stages | saves at the desk, tries new gadgets in their rooms, warps on |
| After the end | loads the save, counts all other monkeys as caught, wins the last fight, then tries the survival mode |

While it plays, it keeps the player alive: energy and lives are filled up. If a run hangs, change `story.py` and make an empty file `reload` in the folder of the run: it goes on with the new
script from where it stands.

## Beside the story

    python sandbox.py a cards=<folder> file=0 stages=western,castle each=300           each gadget and each costume
    python sandbox.py b cards=<folder> file=0 goals=bay_b,plane_e                      the vehicles of these parts
    python sandbox.py c cards=<folder> file=0 visit=woods,castle each=240 fights=5     every part of a stage in the second round, with its enemies
    python tour.py d cards=<folder> file=0 places=super,hobby,gallery,theater,cinema each=3000
    python tour.py e cards=<folder> file=0 places=game0,game1,game2 each=12000 two=1   mini games with two controllers
    python tour.py f cards=<folder> file=0 places=fortune,book,record,studio each=5000  fortune teller, shops, film studio
    python mgs.py g cards=<folder> file=0 area=mgs2_a                                  Mesal Gear Solid from its second part on
    python modes.py h cards=<folder> key=start                                         time attack; key=select: free play; key=pull: the controller is out for a while

## What it proves, and what not

A stage that "has ended" started, ran, ended and led on to the next one without a stop. It does not mean that all of it was seen, that it looked right, or that it is as hard as it should be:
look at the pictures, and play. What was tried so far is in [docs/TESTED.md](../../docs/TESTED.md).

`ape.py` knows where the game keeps things in its memory. The addresses are those of the American version on the console.
