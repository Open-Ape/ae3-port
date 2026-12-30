ae3-port @VERSION@, @DATE@
An unofficial PC port of Ape Escape 3 (PlayStation 2, 2005)

This is a test build. See TESTED.txt for player reports, automated tests and known problems.


GETTING STARTED

The Open-Ape launcher downloads the port and keeps it up to date.
https://github.com/Open-Ape/open-ape/releases

1. Extract Open-Ape to its own folder and run Open-Ape.exe.
2. Select the ISO image of your Ape Escape 3 disc.
3. Choose "Get Ape Escape 3", then "Play".

During play, press F1 to change the controls or picture settings. With the usual settings, click the
touchpad if it is free. Otherwise, press both sticks down for one second.

If the game runs slowly, try Picture > Detail > 1x. For the European version, Picture > Frames per second > As on
the PS2 reduces the work to 50 steps per second after a restart.


WHAT YOU NEED

A 64-bit PC with Windows 11 or Windows 10 version 1909 or later, and Direct3D 11 graphics.
You can use integrated graphics. See TESTED.txt for results on specific PCs.

One disc image is enough. The port reads your ISO in place and leaves it unchanged.
The download contains no game files from the disc.

  American   SCUS-97501   2,174,091,264 bytes   English
  European   SCES-53642   3,947,397,120 bytes   English, French, German, Spanish, Italian
  Japanese   SCPS-15096   2,221,244,416 bytes   Japanese

On Linux, use Proton 10, Proton 11 or GE-Proton. Start ae3-port.exe and keep ae3-port-wine.exe
beside it. The port starts the helper when needed. Most of our Linux tests used GE-Proton11-19
in a virtual machine without a graphics card or controller.


RUNNING WITHOUT THE LAUNCHER

1. Extract the complete archive to a folder where you can save files, such as one in Documents.
   The port writes saves and settings beside the program. Avoid Program Files.
2. Start ae3-port.exe. Windows may warn you about the unsigned executable or block it.
3. Select your .iso file when prompted. To switch discs later, change the path after
   "disc =" in ae3-port.ini.

RecompLauncher uses recomplauncher.json to start the port. Look for saves in
"recompdata\cards" or "recompdata\cards with mods" in the game folder.
One Linux user reported that 0.1.3 launched after 0.1.2 failed.
We have no Windows play reports for RecompLauncher.


CONTROLS

Press a button to claim player 1. The next controller to press a button becomes player 2.
You can connect controllers during play. The keyboard controls player 1.

  Left stick                          W A S D, with left Shift only half way
  Right stick                         arrow keys
  Triangle, square, cross, circle     I J K L
  L1, R1, L2, R2, L3, R3              Q, E or Space, 1, 3, C, V
  Up, left, down, right               T F G H (they turn the camera)
  Start, Select                       Enter, Backspace

  Alt+Enter                           full screen and back
  F1                                  pause and open the port menu
  Tab                                 hold to speed up
  F9                                  save a picture and mark the time in the log

For a picture in 16:9, choose "Widescreen" in the options of the game.


THE PORT'S MENU

Press F1. With Automatic, click the touchpad if it is free. Otherwise, hold both sticks down
for one second. This also works if your controller lacks the button you chose.
If you choose "None", use F1 or the menu key you have set.

If F1 already controls the game, it keeps that job after an update. Close the game and
open ae3-port.ini. Under [menu], set key = F2 if F2 is free, or choose another unused key.
Add the [menu] heading if it is missing. Save the file and start the game again.

Use the D-pad or left stick to move. The bottom face button selects and the right face
button goes back, even if you remap them for the game. Use the arrow keys, Enter and Esc
on the keyboard, or click the arrows beside a setting with the mouse.

  Controller                    Select (bottom)     Back (right)
  DualSense or DualShock 4      Cross               Circle
  Xbox                          A                   B
  Switch 2 Pro                  B                   A

Choose "Go on" to resume. "Close the game" asks for confirmation and discards unsaved progress.
During recovery, the menu button opens only the prompt to close the game.

At startup and after a stop, release any held buttons. Use left or right on the D-pad to
highlight an answer. The bottom face button confirms that answer. The right face button
always answers No. To resume an interrupted session, leave Yes highlighted and press the
bottom face button. On Switch 2 Pro, B confirms and A answers No. Choosing No may cost
you unsaved progress.

The game's own menus keep their original controls. With the usual layout, Cross or Circle
selects and Triangle or Square goes back in most menus, including on the Japanese disc.

Most changes take effect immediately. Resume play to see changes to Detail,
Smoother ground and See farther.
The menu marks settings that require a restart. When you resume, the port saves your changes
to ae3-port.ini.

- To remap a button or key, select its row and press the new button. A button can move from another
  action. Check both rows after a change. Right adds another binding. Press Left twice to clear
  an optional row.
  Esc cancels. In-game hints still show the original buttons.
- If Player 1 used a controller in the last minute and it disconnects, the game pauses. Reconnect it, pick another or use the keyboard.
- If another program, such as Steam or DS4Windows, shows your controller a second time and it becomes player 2,
  set "Player 2" to "None" under Controls. If you set "Player 1" to "None", only the keyboard plays.
- The white dots show physical stick movement. The green dots show the input the game receives
  after your settings, including swapped sticks. Movement inside the gold ring is ignored.
- Under Speed, choose 75, 50 or 25 percent to slow down a difficult section until you change
  the setting or quit. Hold Tab to run at twice the speed, four times the speed or as fast as
  your PC allows. Music and voices keep their pitch.
- Under Picture you can enlarge the menu text up to three times. To see individual TV scanlines
  you need at least 1344 pixels of height, or 1536 for the European version. At 1080p the effect
  only softens the picture.
- Under F1 > Picture > See farther, Original (PS2) uses the game's usual drawing distance.
  Full detail can show monkeys up to twice as far away. It keeps the close-up models
  on distant figures where available. It also keeps some distant scenery in view
  and uses sharper textures. Resume play to see the change.
  Try the flower boxes under the blue shutters at Seaside Resort.
  Original (PS2) is the default. Both choices work without mods. Some objects still pop in.
  Full detail uses extra graphics memory. Photos can show distant monkeys too.
  Chance and sound timing can change slightly.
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
from "pal_disc" to "title". A few mods can use the Japanese disc as well, also with the European version.

With port 0.1.4 and launcher 0.1.2, rekkuson added two choices for the Japanese disc.
"Films and cutscenes" changes the story films and the voices in the opening.
"Title screen logo and song" changes the title and the pictures in the opening.
You can choose them separately. The menus and subtitles stay in American English.


OPTIONAL GAME SETTINGS

These settings are off by default. You can change them in Open-Ape 0.1.1 or later, or in ae3-port.ini.

  steady_intro = yes        Prevents the camera from speeding up at the start of a stage with
                            fps = original. The other frame rates already do this.
  quick_station = yes       Shortens waits in the space station.
  quick_transitions = yes   Shortens waits at the seaside and in the TV Station before stage selection.
  kei_jacket = yes          Keeps his knees and undershirt from poking through in most poses.
                            No change on the Japanese disc.

Quick transitions is experimental. You can also turn on Kei's jacket fix under Picture
in the F1 menu. Restart the game to see the change.


MODS

All three mods start off. To choose one in the game, hold both sticks down for a second, click the touchpad
or press F1. Open Mods, choose a mod and switch on "Play with it". Use left and right to change its settings.
You can also choose Mods in Open-Ape.

Changes take effect at the next start. You can go back to the game and save first. "Start again now" asks
before it closes the game and starts it again. Everything since your last save is lost.

- New Game Plus adds a choice at the title screen. On the American disc, "New Game" starts
  the original story and "New Game Plus" starts the expanded one. Both stories share six slots in
  the active save folder. Pick a free slot to keep both stories. Survival opens immediately.
- Modern camera puts the camera on the right stick by default. R1 jumps and R2 uses your gadget.
  Choose Original to keep the game's controls. With either layout, Time Attack displays new
  records without saving them to your regular saves.
- Cheats offers endless lives, all gadgets and no damage. It uses the shared folder for modded
  saves even when all its options are off.

The pirate harbor, fishing village, vent tunnel and twins' room require the Japanese disc.
If you play the US or European version, select your Japanese ISO under Mods in Open-Ape or put
its path after "jp_disc =" in ae3-port.ini. Enable "Lost places" in New Game Plus.
In Tomoki City, the highway and factory doors lead through the vent tunnel on every visit,
including Time Attack and Free Play. Choose the normal stage at the gate to keep your catches.
In the tunnel, the switch by the platforms adds steps. The wheel beside the first fan
stops both fans. As Cyber Ace, spin the right stick for four Spark hits. Morph Energy
comes back beside the wheel. You can still get through without Cyber Ace.
For directions to each room, see mods\new-game-plus\README.txt.

To add another mod, choose its .zip file in Open-Ape. Without the launcher, take only the mod's own folder
out of the zip and put it in "mods" beside ae3-port.ini. Keep your own list.json and ae3-port.ini. A zip
could bring settings that switch on other mods or let a program run without asking you.

You can switch mods on in the menu or in mods\list.json. For example, this switches on Modern camera.

  { "format": 1, "mods": [ { "id": "camera-stick", "on": true } ] }

- If two added mods replace the same file, the higher one wins. If a mod does not fit your
  disc or this version of the port, the game starts without it, and the log says why.
- The whole game uses one save folder at a time. If any active mod requires separate saves
  or has "Keep saves apart" on, the game reads and writes saves in "cards with mods".
  To return to regular saves, turn off mods that require separate saves. In Open-Ape, clear
  "Keep saves apart" for any mods you leave on. Then restart the game.
  The backup folder is "cards before mods". If you chose a different name for "cards", use it
  in place of "cards" in both folder names.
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


SAVES AND UPDATES

With Open-Ape, the default player folder is Documents\Open-Ape\Ape Escape 3. If you start
the port directly, look beside ae3-port.exe. Each disc region has its own saves.

The first memory card is the folder cards\card1. If you are starting with an empty card, let
the game format it. If you expected to see an existing save, check the disc region and player
folder first. To add a second card, create cards\card2.

To back up your progress, copy "cards" and, if present, "cards with mods" to a safe location.

Close the game before switching versions. For a manual update, unpack the new version in a fresh
folder. Copy the following from the old folder before you start the game.

  - ae3-port.ini
  - "cards", "cards with mods" and "cards before mods", if present
    If you chose a different name for your cards, use that name in place of "cards".
  - mods\list.json if present. Otherwise, keep the new list.
  - The folders for any mods you added yourself

Keep the new copies of the three bundled mods. New settings use their defaults.
If a save is missing, check the disc region, the "cards" path under [game] in ae3-port.ini
and which mods are on before you format a card.


IF THE GAME STOPS

Restart the game. If the port offers to resume the session, you can try again from a few
seconds before the problem. Otherwise, load your last save. Older versions can still load
your saves, but they cannot resume a recording made in 0.1.4.

For a picture or sound problem, press F9 when it happens. This saves a picture and marks
the time in the log. Include the port version, disc region, stage, enabled mods and the
last thing you did in your report. If a message appeared, include its exact wording.

  https://github.com/Open-Ape/ae3-port/issues
  https://discord.gg/NeUzz78wzC

The port sends no report automatically. The session folder under "logs" can contain your
starting saves, controller inputs, screenshots and personal paths. Check the contents before
sharing any files. Never send disc images, extracted files or someone else's saves.


UNINSTALLING

Back up your saves first. If you run the port directly, deleting its folder also removes
the saves, settings and logs stored there. Open-Ape keeps those in the player folder.


SOURCE AND LICENSE

The source of this version: @SOURCE@
The port is free software under the GNU General Public License, version 3 (LICENSE.txt). CREDITS.txt names
everybody whose work is in it, LICENSES-OF-OTHERS.txt has their licenses.

The compiled game in the folder "image" is made from ae3-decomp, a reconstruction of the game's own code. The
notices there say whose that code is: https://github.com/Open-Ape/ae3-decomp

ae3-port is an unofficial fan project. It is not affiliated with or endorsed by Sony Interactive
Entertainment. Ape Escape and PlayStation are its trademarks, used here only to identify the game and the
console.
