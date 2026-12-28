ae3-port @VERSION@, @DATE@
An unofficial PC port of Ape Escape 3 (PlayStation 2, 2005)

This is an early version. TESTED.txt says what has been tried, what has not, and what is known not to work.


WHAT YOU NEED

- The image of your own disc of the game, an .iso file. One is enough, and it can be any of these three:
    American version (SCUS-97501), 2,174,091,264 bytes, in English
    European version (SCES-53642), 3,947,397,120 bytes, in English, French, German, Spanish and Italian
    Japanese version (SCPS-15096), 2,221,244,416 bytes, in Japanese
  The port plays the version that is on your disc. No file of the game is part of this download.
- Windows 11, or Windows 10 from version 1909 on, with 64 bits. A graphics card or chip with Direct3D 11.
  Somebody has finished the game on a PC with a GeForce RTX 5070 Ti. Version 0.1.2 was made for PCs without a
  separate graphics card. A script has tried it on the built-in graphics of a Core i7 of the 11th generation
  and of a Core Ultra 5.
  If it is too slow on your PC, press F1 in the game and choose 1x for "Detail" under Picture. And please tell
  us: the log of the session says how long the pictures took.
  If the European version is slow, try "As on the PS2" under Frames per second. This cuts the number of
  steps the PC has to do by about a sixth.
- Nothing has to be installed.
- On Linux: Proton 10 or 11, or GE-Proton. Start ae3-port.exe there too, not ae3-port-wine.exe: that file has
  to lie beside it, and it is started by itself when it is needed. On Windows it is never used. So far this
  was only tried on a virtual PC, mostly with GE-Proton11-19, without a graphics card and without a controller.
  Please tell us how it runs for you.


HOW TO START

The easiest way is the Open-Ape launcher. It gets the port, starts it and brings new versions:
https://github.com/Open-Ape/open-ape

Without the launcher:

1. Unpack everything into a folder of its own, for example in your documents. Not in "Program Files":
   the port keeps your saves beside itself, and programs may not write there.
2. Start ae3-port.exe. It has no signature, because these cost money, so Windows may say that it has
   protected your PC. "More info" and "Run anyway" start it. Where "Smart App Control" is on, Windows 11
   does not run such programs at all.
3. The first time it asks for the .iso file. It reads the file where it is and changes nothing in it.
   To play another version later, write its file behind "disc =" in ae3-port.ini.

The file recomplauncher.json is for another launcher, RecompLauncher (https://recomplauncher.com). It tells
that one how to start the port. A person has tried this on Linux with version 0.1.2, which did not run there
yet; this version should. We have not heard from anybody who has played with it on Windows. With it, your
saves should lie in the folder recompdata\cards of the game.


CONTROLS

Every controller that Windows knows is found by itself, also while the game runs. The first one on which
you press a button is player 1, the next one player 2. The keyboard always belongs to player 1:

  Left stick                          W A S D, with left Shift only half way
  Right stick                         arrow keys
  Triangle, square, cross, circle     I J K L
  L1, R1, L2, R2, L3, R3              Q, E or Space, 1, 3, C, V
  Up, left, down, right               T F G H (they turn the camera)
  Start, Select                       Enter, Backspace

  Alt+Enter                           full screen and back
  F1                                  the port's menu: the game stands still meanwhile
  Tab                                 hold it, and the game runs faster
  F9                                  marks the moment, see below

For a picture in 16:9, choose "Widescreen" in the options of the game.


THE PORT'S MENU

Press F1. With a DualSense or a DualShock 4, click the touchpad. With other controllers, press both sticks
down for a second. That also works when you have chosen a menu button that this controller does not have.
If you choose "None", use F1 or the menu key you have set.

Choose with the directional buttons or the left stick. Cross selects and Circle goes back. On the keyboard,
use the arrows, Enter and Esc. With the mouse, click the small arrows beside a value to change it. "Go on"
brings you back to the same moment of the game. "Close the game" asks first. What you have not saved is lost.
While the port goes through an earlier start, F1 or the menu button opens just this question.

When the port asks a question before the game or after a stop, choose Yes or No with Left or Right. Cross,
the lowest of the four buttons, takes the marked answer. Circle, the right one, answers No. A button you are
holding has to be released first.
The menu and these questions have been tried with a simulated controller. Nobody has tried them with a
real controller or on a Steam Deck yet.

In the menu are the window and the colors, the volume, buttons and keys, who plays with which controller, and
the speed. What you change counts at once. Only "Detail" and "Smoother ground" are not to be seen before the
game goes on, and a few lines say that they count from the next start. When you go on, the port writes your
changes into ae3-port.ini.

- Buttons and keys: choose a line and press the new one. If another line had it, the two change places. Right
  adds a second one, and left takes away what is there, but only with a second press. Esc leaves everything as
  it was. The game still shows the original buttons in its hints.
- If your controller goes away while you play, because its battery is empty or the cable came out, the menu
  opens and the game waits. Connect it again, take another one or use the keyboard.
- If another program, such as Steam or DS4Windows, shows your controller a second time and it becomes player 2,
  set "Player 2" to "None" under Controls. If you set "Player 1" to "None", only the keyboard plays.
- The two circles show your sticks. The white dot is the stick, the green one is what the game gets from it,
  and inside the gold ring nothing happens yet.
- Speed: for a hard place the game can run at 75, 50 or 25 percent. That stays until you change it or leave
  the game. While you hold Tab it runs twice as fast, four times as fast, or as fast as your PC can. Voices and
  music keep their pitch.
- Under Picture you can make the words of the menu up to three times as large. The lines of an old television
  need a picture that is at least 1344 pixels high, or 1536 with the European version. Full HD has 1080, so
  there the picture only becomes softer.
- Frames per second is under Picture in the launcher and in the F1 menu. A change takes effect the next
  time you start the game. In ae3-port.ini this is fps under [picture]. Even if you keep your file from
  0.1.3, you get 60 unless you choose another rate.

  60                     The usual choice for all three discs. The game runs at 59.94 steps a second and
                         draws every step.
  As on the PS2          50 on the European disc and 59.94 on the other two. As in 0.1.3, the game can
                         skip pictures and hurry for half a second after some loads. Use fps = original.
  90, 120, 144, 165,     The game runs at the same speed as with 60. The PC draws extra pictures between
  180, 240               steps when it has time for them.
  As fast as the screen  Like the higher rates, using the rate of your screen. Use fps = screen for this.
- Under Mods, switch mods on or off, change their settings and see why the port left one out. Changes take
  effect the next time you start. You can also choose "Start again now".

ae3-port.ini holds all settings, also those that are not in the menu. It is a text file with an explanation for
every line. The port reads it when it starts.


THE THREE VERSIONS

The European version asks for your language when it starts. It keeps its taller picture and plays its films
at 25 pictures a second. Its saves work at both 50 and 60. Best times are in hundredths of a second at both
rates. For a close race, use the same setting as before, since the game checks the controls more often at 60.
The Japanese version has everything in Japanese.

If you play the American version and also own the European or the Japanese disc, the game can take voices,
the names and notes of the monkeys and a few monkeys from there. You never need this, and it is off at first.
The launcher has a page for it from its version 0.1.1 on, "Regional content". In ae3-port.ini it is the part
from "pal_disc" to "voices". A few mods can use the Japanese disc as well, also with the European version.


THINGS THAT YOU CAN SWITCH ON

These four change small things of the game itself. All of them are off at first. They are in ae3-port.ini,
and in the settings of the launcher from version 0.1.1 on:

  steady_intro = yes        keeps the camera from hurrying at the start of a stage with fps = original
                            (at 60 and above it never hurries)
  quick_station = yes       shorter waits in the space station
  quick_transitions = yes   shorter waits in the TV Station, before you choose a stage, and at the seaside
  kei_jacket = yes          Kei's knees do not come through his jacket (not in the Japanese version, where he
                            has another model)

The last one is in the port's menu as well, under Picture. The last two are still on trial. If something looks
odd with them, please tell us.


MODS

All three mods start off. To choose one in the game, hold both sticks down for a second, click the touchpad
or press F1. Open Mods, choose a mod and switch on "Play with it". Use left and right to change its settings.
You can also choose Mods in Open-Ape.

Changes take effect at the next start. You can go back to the game and save first. "Start again now" asks
before it closes the game and starts it again. Everything since your last save is lost.

- New Game Plus adds a second story to the main menu. On the American disc, Start becomes two choices when
  you switch on the mod. Choose New Game for the original story or New Game Plus for the restored places,
  monkeys and fights. Both use your normal saves. Survival is open from the start.
- Modern camera. Look around with the right stick. R1 jumps, R2 uses your gadget. With your normal saves,
  Time Attack shows new best times but does not save them while this mod is on.
- Cheats. No damage, endless lives, all gadgets and more. Has its own saves.

One copy of the game is enough, American, European or Japanese.
Not included without the Japanese disc: Four cut rooms (pirate harbor, fishing village, vent tunnel, twins' room). Everything else works with the disc you have.
If you play the Japanese version, you already have them. Otherwise, choose the image of your own Japanese
disc under Mods in Open-Ape. Without the launcher, put its path after "jp_disc =" in ae3-port.ini.

To add another mod, choose its .zip file in Open-Ape. Without the launcher, take only the mod's own folder
out of the zip and put it in "mods" beside ae3-port.ini. Keep your own list.json and ae3-port.ini. A zip
could bring settings that switch on other mods or let a program run without asking you.

You can switch mods on in the menu or in mods\list.json. For example, this switches on Modern camera.

  { "format": 1, "mods": [ { "id": "camera-stick", "on": true } ] }

- If two mods want the same thing, the one that stands higher in the list gets it. If a mod does not fit your
  disc or this version of the port, the game starts without it, and the log says why.
- Before a mod that changes how the game plays uses your saves, the port copies them into the folder "cards
  before mods". Mods that give you things or skip parts of the game have saves of their own, in "cards with
  mods".
- If the game stops in a mod, the next start asks whether to go without it. "on = no" in the part [mods] of
  ae3-port.ini switches off all of them at once.
- Some mods have program code. It can do on your PC whatever you can do there yourself, and nobody checks it
  for you. Take mods only from people you trust. The launcher asks before you allow code from outside the
  port and again when that code changes. The game menu cannot give this permission.
- Without the launcher, open a command prompt in the folder of ae3-port.exe and run

    ae3-port.exe --check-mods json

  Find the line with the mod's id. If you trust the code, copy the 64 characters of code_sum from that
  line, without the quotes. In ae3-port.ini, under [allowed code], write the id, an equals sign and those
  characters. For a mod called moon-jump it would look like this, with your own code_sum in place of the dots.

    [allowed code]
    moon-jump = ...

  If the code changes, the mod stays off until you allow the new code. The three mods that came with
  the port already have permission.
- You can make mods yourself. The first one is a picture, and you need no knowledge of programming for it:
  https://github.com/Open-Ape/ae3-port/blob/main/docs/mods/README.md


SAVES

The game saves on a memory card, as on the console. The card is the folder cards\card1, beside the
settings: here, or with the launcher in Documents\Open-Ape\Ape Escape 3. If the game says that the card is
not formatted, let it format the card: it is only this folder. For a second card, make a folder
cards\card2. To keep a copy of your saves, copy the folder "cards" and, if it is there, the folder
"cards with mods": it has the saves of mods that have their own, like Cheats.

The American, the European and the Japanese version keep their saves apart, all on the same card. None of
them can load a save of another one.

Without the launcher, unpack a new version into a new folder. From the old folder copy ae3-port.ini and
every folder whose name begins with "cards", including "cards with mods" and "cards before mods" if you
have them. Copy mods\list.json, which says what is on, and the mods that you have added. Keep the three
mods that came with the new version. Where a setting is missing in the old file, the usual choice applies.


WHEN IT STOPS

If something is wrong, the port ends the game and says so in a window. Start it again: if it can, it offers
to go on from a few seconds before. Otherwise load your last save. Older versions cannot go on from a
recording made with 0.1.4. You can still load your saves.

You help the port if you report it: https://github.com/Open-Ape/ae3-port/issues, or on Discord:
https://discord.gg/NeUzz78wzC. The window names a folder in "logs". Pack this folder and send it with a
sentence about what you did. With it, the same moment can be played again.

It holds the log, the buttons that you pressed, and your saves as they were at the start. The log names
your graphics card, sound device and controllers, and it can name folders of your PC. All of it is there to
be read before you send it. The port itself sends nothing anywhere.

If something only looks or sounds wrong, press F9 at that moment: a picture and the time go into the same
folder.

Please never send your disc image or files from it.


HOW TO GET RID OF IT

Delete the folder. The port writes nothing anywhere else. With the launcher, your saves, settings and logs are
in Documents\Open-Ape\Ape Escape 3.


SOURCE AND LICENSE

The source of this version: @SOURCE@
The port is free software under the GNU General Public License, version 3 (LICENSE.txt). CREDITS.txt names
everybody whose work is in it, LICENSES-OF-OTHERS.txt has their licenses.

The compiled game in the folder "image" is made from ae3-decomp, a reconstruction of the game's own code. The
notices there say whose that code is: https://github.com/Open-Ape/ae3-decomp

ae3-port is an unofficial fan project. It is not affiliated with or endorsed by Sony Interactive
Entertainment. Ape Escape and PlayStation are its trademarks, used here only to identify the game and the
console.
