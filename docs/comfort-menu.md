# The port's menu

What it offers and how it is used stands in [the player's guide](README-for-players.txt). The words, limits and usual values
are in `platform/setting_words.cpp`. `ae3-port --settings-list json` prints them, and the launcher takes them from there.

## What happens at a pause

The game's thread asks for the menu once in every field, in `Screen::field()`, when the messages of the field before are taken in. While the menu is open
the thread stays there. So the game's memory, its clock and its sound stand still, and the watchdog knows that this wait is meant.
The last picture is drawn again and again, with the menu over it in the pixels of the window. A picture that goes into a file never shows the menu.
Nobody hears the game meanwhile, the controllers stop shaking, and Windows may switch the screen off. The log does not take the pause for a slow game or for
a gap in the sound.

Colors, window settings, sound and controls update while the menu is open. Resume play to see changes to
Detail, Smoother ground and See farther. For a field or two the picture can be as coarse as on the console.
The menu marks settings that need a restart.

Detail affects the picture the game reads back from the graphics card in the TV studio.
Changing See farther from Original (PS2) to Full detail also changed drawing memory and some sound samples
in a [recorded American session](TESTED.md#new-in-014-including-the-ports-menu-buttons-picture-and-speeds).

A key or a button that has done something in the menu stays away from the game until it is let go: the game goes on only then. What was held before
and all the time is not touched. The other way round, a key or a button that the player has given to the game never opens the menu. If the game has
the touchpad, "Automatic" means both sticks, as on a controller without one.

If the controller of player 1 goes away and somebody has used it in the last minute, the menu opens by itself, because nobody could play on. Otherwise
one sentence over the picture says it. The first start of all says how the menu opens, once (`[menu] hint` in the settings file), and so does Esc in the
running game, unless Esc is a key of the game.

## How a line behaves

- While brightness, contrast, color strength or the television look is chosen, there is only a low plate with this one line, and nothing makes the picture
  darker. The player has to see what changes. Any other line brings the page back. With the mouse the page goes only when an arrow is clicked, and comes
  back when the mouse leaves the plate.
- A click on the words of a line only chooses it, and the arrows beside the value change it. Pages, ticks and lines that wait for a press are the exception.
  For half a second after a new page or a question no click counts, so a double click does nothing by accident.
- Left clears a button or a key only with a second press, "Usual keys" and "Back to the usual" ask as well, and the answer stands below the lines. The
  first press only asks. What the game's own menus need cannot be cleared, neither button nor key.
- On lines that wait for a press, left and right do not count while up or down is held.

When the game goes on, a thread of its own writes the changes into the settings file. It reads the file again, changes only the lines in question,
and puts a new file in the place of the old one. The launcher or a program that looks for viruses may be busy with it, so it is tried for a second.
If that does not help, the player is told, and the changes go along with the next ones. The layout of one kind of controller holds only what is
different from the one for all.

## Other speeds

The practice speed stays until the program ends. While the key for fast forward is held, that speed comes first. The corner of the picture shows the
speed that is asked for, "Show speed" the one that is reached, and the log every change. Only the time between two fields changes, never what the game
calculates in them. Without a limit there is no wait at all, and as many pictures are shown as the screen has refreshes. A PC that does not get as fast as
the player wants still shows 30 in a second, and the detail does not go down because of it.

The speaker puts the sound together from pieces of 20 milliseconds, both sides at once. Each begins where it goes on best from the one before, so the
pitch stays. It goes by the pace of the samples that come, not by the wish: a PC that does not get as far as the player wants has no holes in its sound.
At the usual speed the samples go through as they are. The file of `--sound` is written before all this.

## Where it stands

| File | What |
|---|---|
| `runtime/program/menu.h` | What the menu says, and what a press does |
| `runtime/program/menu_draw.cpp` | How a page looks, for any window and any size of the words |
| `runtime/program/menu_session.h` | The thread that writes the settings file, and the presses of a test |
| `runtime/program/menu_on_screen.cpp` | Pausing (`wait_for_menu()`), applying changes (`apply_menu()`) and setting the speed (`set_speed()`) |
| `renderer/window/overlay.h` | Draws plates and words over the finished picture |
| `platform/setting_words.h`, `settings.h` | The words, and the settings file |
| `platform/sound_stream.h` | The sound at other speeds |

## Tests

Run them on a hidden desktop. They need no disc.

- `program_menu`: the way through the menu, buttons and keys, the mouse, a controller that goes away, and whether every word fits, from small windows to very
  wide ones, with letters up to three times as large. `menu_tests.exe <folder>` also writes a picture of every page into that folder.
- `program_screen_menu` and `program_screen_menu_open`: a pause within one field, changes that are seen at once, a window that is closed meanwhile, a graphics card
  that is lost or cannot draw the menu, a long pause, and saving.
- `platform_settings`: changes in files of all kinds, also while somebody else writes or the file cannot be written.
- `platform_tempo`: from every speed to every other one without a click or a hole, a PC that is slower than the wish, a pace that changes all the time.
- `renderer_comfort`: the time between two fields.

For a private recording, make the usual run with `--draw hidden --input <recording>` twice, with fresh copies of the same cards, the same date and the same
number of fields, and the second time with `--menu-test <file>`. This file opens and closes the menu at field 80, chooses 75 percent at field 200, holds
fast forward from field 300 on and lets it go at field 450:

```text
80 F1 F1
200 F1 Down Down Down Down Enter Left F1
300 fast
450 release
```

Each line stands for one field, in increasing order, and has to close the menu again that it opens. The keys have the names of the settings file. They go to the
menu alone and never into the recording, and the player's settings are not touched. For the speed changes above,
memory, buttons, sound, pictures and saves must match byte for byte. The logs must match apart from the version,
graphics timings and messages about the menu and speed.

Keep Detail and See farther the same for that comparison. Check each separately and report any differences.
In a hidden run Detail changes only when a picture is saved, so use `--pictures` and a small `--every` value.
Hidden runs do not wait for the clock. Check actual speed and listen to the sound in a window.
