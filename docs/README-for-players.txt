ae3-port @VERSION@, @DATE@
An unofficial PC port of Ape Escape 3 (PlayStation 2, 2005)

This is an early version. TESTED.txt says what has been tried, what has not, and what is known not to work.


WHAT YOU NEED

- The image of your own disc of the game: an .iso file of the American version (SCUS-97501). It is
  2,174,091,264 bytes long. No file of the game is part of this download. The European and the Japanese
  version do not run yet.
- Windows 11, or Windows 10 from version 1909 on, with 64 bits. A graphics card or chip with Direct3D 11.
  Somebody has finished the game on a PC with a GeForce RTX 5070 Ti. This version was made for PCs without a
  separate graphics card. A script has tried it on the built-in graphics of a Core i7 of the 11th generation
  and of a Core Ultra 5.
  If it is too slow on your PC, write "scale = 1" in ae3-port.ini, or choose "As on the console" for "Detail"
  in the settings of the launcher. And please tell us: the log of the session says how long the pictures took.
- Nothing has to be installed.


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

The file recomplauncher.json is for another launcher, RecompLauncher (https://recomplauncher.com). It tells
that one how to start the port. Nobody has tried this yet. With it, your saves should lie in the folder
recompdata\cards of the game.


CONTROLS

Every controller that Windows knows is found by itself, also while the game runs. The first one on which
you press a button is player 1, the next one player 2. The keyboard always belongs to player 1:

  Left stick                          W A S D, with left Shift only half way
  Right stick                         arrow keys
  Triangle, square, cross, circle     I J K L
  L1, R1, L2, R2, L3, R3              Q, E or Space, 1, 3, C, V
  Up, left, down, right               T F G H
  Start, Select                       Enter, Backspace

  Alt+Enter                           full screen and back
  F9                                  marks the moment, see below

For a picture in 16:9, choose "Widescreen" in the options of the game. ae3-port.ini has everything else:
size of the window, full screen, how fine the picture is, which graphics card draws, volume, and other
keys. It is a text file with an explanation for every line. The port reads it when it starts.


SAVES

The game saves on a memory card, as on the console. The card is the folder cards\card1, beside the
settings: here, or with the launcher in Documents\Open-Ape\Ape Escape 3. If the game says that the card is
not formatted, let it format the card: it is only this folder. For a second card, make a folder
cards\card2. To keep a copy of your saves, copy the folder "cards".

A new version of the port without the launcher: unpack it into a new folder, and copy ae3-port.ini and the
folder "cards" from the old folder into it.


WHEN IT STOPS

If something is wrong, the port ends the game and says so in a window. Start it again: if it can, it offers
to go on from a few seconds before. Otherwise load your last save.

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
