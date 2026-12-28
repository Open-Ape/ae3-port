# platform: controllers, sound, settings

Everything between Windows and the port that is neither picture nor file. Only Windows' own libraries are used.

| File | What |
|---|---|
| `pads.*` | `Pads`: what the program uses. The two pads of the console, from whatever is plugged in, and the keyboard |
| `pad_state.*`, `layout.*` | Physical reports, stick and trigger response, button layout and the way into `ae3::Pad` |
| `ports.*`, `controllers_list.*` | Who plays with which controller, and the launcher's live list |
| `switch2.*`, `switch2_setup.h`, `switch2_controllers.*` | Nintendo Switch 2 Pro Controller over USB. WinUSB starts reports, HID carries buttons, sticks and rumble |
| `sony.*` | The reports of DualSense and DualShock 4 as bytes, both ways, by USB and Bluetooth |
| `sony_controllers.*` | Finds and opens these two; a thread for each one waits for its reports |
| `polled_controllers.*`, `gaming_input.cpp` | Xbox controllers (XInput), and all others that `Windows.Gaming.Input` has a layout for |
| `motors.h`, `controller.*`, `keyboard.*` | Rumble, the shared controller interface and the keyboard |
| `speaker.*` | `Speaker`: what the program uses. The thread that feeds the sound card |
| `sound_stream.*` | The buffer between the game's clock and the card's: speed, filter, fades. Knows neither device nor clock |
| `wasapi.cpp`, `sound_format.*`, `sound_device.h` | Windows' side of it, and the card's format |
| `settings.*` | `Settings`: the file `ae3-port.ini` |
| `tests/` | See below |

## How the program uses it

```cpp
auto settings = platform::Settings::load(folder / "ae3-port.ini"); // show settings.complaints to the player
platform::Speaker speaker(settings.volume / 100.0, settings.mute, platform::make_windows_sound, 1001.0 / 60000); // seconds of a picture; 1.0 / 50 with the European version
platform::Pads pads({.settings = &settings}); // settings must outlive pads

// At the first request for a live pad in a field
const auto live = pads.read_both();

// after each picture
speaker.push(second_processor->take_sound());
```

- The game's thread reads both ports once per field, applies live settings and merges the keyboard into player 1.
  `World::pad` records the result in the usual six bytes per pad. Replay uses those bytes directly. Neither path waits for a device.
- `rumble` has to be repeated: an order counts for one second. The game's pad driver sends the motors' values with every picture anyway.
- The window needs no connection to this. The focus is taken from Windows (the window in front belongs to this program), and
  the keyboard is read as it is at the moment, because `renderer::Window` only tells when a key goes down.
- `pads.names()` gives "DualSense, port 1" or "Xbox controller, press a button". `speaker.state()` has the device's name and the counters.
- A program without a window has no focus. It gets pads at rest, unless `Options::focused` says otherwise.

## Controllers

**Choose a controller.** In `[controllers]`, set `player1` and `player2` to `automatic`, `none` or an ID from the list.
Automatic gives the first open place to the first controller used, by a button or a stick at least halfway. It stays there until unplugged.
A fixed controller gets its place even when untouched. While it is away that place works like automatic. When it comes back, whoever played there gets
the other place, if that is free, with the next thing they press. The keyboard always stays with player 1.

**Live list.** `pads.devices()` returns physical buttons, trigger travel and calibrated stick positions before the layout and dead zones, even for unassigned pads.
The assignments come from the last game poll. `ae3-port --controllers json` prints the same list, without the players, as one UTF-8 JSON object per line.
The first line can contain an empty list while Windows looks for devices. Changes follow at most 60 times a second. Close standard input to stop it.
Stick coordinates run from 0 to 255, centred at 128, with right and down positive. A trigger counts as a physical button from 30.

**Identity.** The ID of a Sony controller comes from its radio address: the same by cable, by radio and on another plug. A Switch 2 controller, and one without an address, has its device path instead.
Windows.Gaming.Input supplies a local ID. These numbers and paths are hashed. XInput only gives a slot, so its ID can follow a different pad after a reconnect.
XInput and Windows.Gaming.Input report the connection as `other`.

**One controller, two connections.** A Sony controller that plays by radio and gets a cable is there twice, with the same address. Both connections share one place.
The one in use stays in use until it is gone or silent for half a second. Then the other one goes on in the same field. In the list the spare one comes last, without a player, and `same_as` holds the ID of both.

**Copies.** Steam, DS4Windows and others show a controller a second time, usually as one for the Xbox. Nothing tells for sure which one it copies, and it can also belong to a friend who plays from far away.
So two different devices never become one, and nobody loses a place to such a rule. But what a program makes up gets a *free* place only with a press of its own: a button that goes down while no real
controller has pressed anything from 0.1 seconds before to 0.05 seconds after it. The same holds for a real controller while a copy already plays.

- A device is made up if a bus that exists only as software (`ROOT\...`) stands on top of it in Windows' device tree.
- Steam's controllers exist only inside of the program that it has started, but their XInput slots tell a number of Valve's (28DE:11FF).
- For all other slots XInput does not tell which device is behind them. They all count as made up while more of them are taken than devices are plugged in for XInput.
- Without a real controller beside them, those that are made up get their places like all others.

A copy that comes more than 0.1 seconds late can still take the second place, and so can one that presses a button over and over while the player holds it.
For playing alone, set `player2 = none`.

**Layouts.** Each line names a console button and one or more physical alternatives. A model section overrides only the lines in it.
The model names are `dualsense`, `dualshock4`, `switch2`, `xbox` and `other`.

```ini
[controller]
cross = circle
circle = cross

[controller switch2]
r1 = r1 gr
l2 = l2 gl
```

Keep a binding for cross, circle, Start and all four directions. The layout for all controllers may use a button that only some of them have, like `cross = touchpad`.
If that leaves another model without one of these seven, this model has the usual layout, so that nobody is locked out of the game's menus. The port menu reads the physical directions and bottom and right face buttons
even when the game uses different bindings. The game still shows its original button hints. Sony reports PS as `home`, the pad click as `touchpad`
and, on full DualSense reports, the microphone button as `mute`. Some system buttons are reserved by Windows or Steam.

In `[controllers]`, `swap_sticks = yes` exchanges sticks first. `dpad_stick = left` or `right` then exchanges the mapped directional buttons
with that stick. Half travel on each axis counts as a direction. Opposite directions cancel when turned into a stick.
The game's own option can reverse the vertical camera direction. The port has no setting for that: turning the stick itself round would also reverse gadgets, movement and menus.

**Nintendo Switch 2 Pro Controller.** Connect it by USB and press a button. The driver matches only 057e:2069.
B, A, Y and X follow the positions of cross, circle, square and triangle. Minus and plus are Select and Start.
L and R are L1 and R1, ZL and ZR are digital L2 and R2, and the stick clicks are L3 and R3.
Home, C, GL and GR can be bound. Capture is unused. Bluetooth, Joy-Con 2 and the original Switch Pro Controller are outside this driver.

Windows must expose the gamepad on interface 0 and WinUSB on interface 1. The two paths are matched by their USB parent.
Setup waits until no old answer is on its way any more, and gives up after 16 of them. Then it asks one question after another. If an answer about the calibration is missing, it
gives up as well, because the late answer would be taken for the one to the next question. The next search, 0.7 to 5 seconds later, tries again. If an answer is missing then too, the
controller is used without the rest of its calibration: a stick that has told nothing gets the middle values. SDL does the same, but at once.
From the calibration come the centre and the travel of each stick, those of the user before those of the factory. The middle values are 2048 for both. Only 64-byte reports with ID 5 are accepted. The small motor drives the high
frequency and the large motor the low frequency on both sides. While active, the wave is refreshed about every 12 ms.

**Original sticks.** The controllers of today move in a circle, so in a corner both axes stay short. A DualShock 2 comes (nearly) to
the end of both. Here a tilt is made longer without changing its direction, until the longer axis shows how far the stick is tilted:
a circle becomes a square. Straight directions keep all their steps. The same rule serves all controllers, because it
is exact for a circle and stops at the end for sticks that come further. What it is based on, from three recorded sessions
(about 33 minutes of play with two controllers; the recordings do not say of which kind):

| Recorded | Corner before, of 127 | After | Untouched stick at exactly 128, 128 before | After |
|---|---|---|---|---|
| First controller, two sessions, both sticks | 104 to 106 (0.82 to 0.83) | 127 or 128 | 14 to 28 % of the time | 98.9 to 99.2 % |
| Second controller, both sticks | 90 (0.71, a perfect circle) | 127 | 0.01 to 0.02 % (it rests at 128, 127) | 99.7 to 99.8 % |

"Untouched" is every moment within 15 of the middle, so a part of the missing percent is a stick on its way.

No DualShock 2 was measured. That its corners reach the end comes from the settings of PlayStation 2 emulators, which stretch
modern sticks by a third for this reason (they stretch every direction and cut off the end; here only the corners are stretched).

**Rest.** Within 6.5 % of the way (Sony) or 8 % (all others) a stick is at 128. Behind that it begins at 128 without a jump. Microsoft
recommends 24 % for XInput; the game has a dead zone of its own.

**Direct sticks.** `stick = original` keeps the response above. The game then ignores the first 45 of 120 steps in every direction and stretches the rest.
`stick = direct` begins where the game begins: a tilt behind the place of rest becomes `45 + 0.625 × tilt`, at most 120, in the same direction. So the game feels the first step
already, half a tilt as half a tilt and the end as the end, also in the corners. The place of rest stays, because untouched sticks do not lie still in the middle (see the table), and the hero would walk by himself.
Who gets a place and what counts as a direction for `dpad_stick` goes by the tilt itself, not by this answer. The ring in the menu is the part of the way that does nothing.

**Triggers.** `trigger = 30` sets the point where the game counts a pull, from 1 to 255. Remapped triggers keep their pressure.
A digital button bound to a trigger gives 255. The game loads the driver without pressures (see `services/README.md`), so today it never sees them.

**Rumble.** `rumble = 100` scales both motors from 0 to 100 percent. The game orders 0 to 255 on the large motor and on or off on the small one.
Rumble stops with the game's order, without the focus, one second after the last order, and when the program ends in an orderly way. The order to stop is sent twice, because by radio one can get lost.

**Threads.** One looks for new Sony and Switch 2 controllers (when Windows announces a device, and every 5 seconds). One owns XInput and
`Windows.Gaming.Input`: it asks connected ones every 2 ms and looks into empty places every 3 seconds. Each Sony and Switch 2 controller has its own thread. If one
sends nothing for half a second (out of reach), it is at rest instead of running on.

**`Windows.Gaming.Input`** costs 40 ms at the start on the search's thread, 1.4 MB and 4 threads. It must not bring a controller a second time that XInput serves. By cable, Xbox controllers have other numbers there than in the path of their device, so everything
from Microsoft is left out, and everything whose own numbers stand in no ordinary device path (`served_already`).

**Keys** when there is no settings file:

| | |
|---|---|
| Left stick | W A S D; with left Shift only half way |
| Right stick | Arrows |
| Triangle, square, cross, circle | I J K L, as they lie on the controller |
| L1, R1, L2, R2, L3, R3 | Q, E or Space, 1, 3, C, V |
| Up, left, down, right | T F G H |
| Start, Select | Enter, Backspace |

While Alt is held no key counts, and a key that went down with Alt does not count until it is pressed again: Alt+Enter is the full screen, not Start.

## Sound

The game delivers 801 pairs of samples for each picture, or 960 with the 50 pictures a second of the European version. The card takes 480 every 10 ms. Between them lies a buffer. It is held near
a target by playing up to 0.5 % faster or slower through a filter (48 steps of sin(x)/x in a Kaiser window), which also makes the rate
of the card. Within 7 ms of the target the speed hardly moves; beyond that it does, and the difference of the clocks is learned.

**Why 40 ms.** So much waits on average when the card asks. A lump of 16.7 ms swings the level by 8.3 ms up and down. A screen with 60 Hz shows
59.94 pictures, so once in 17 seconds a refresh gets none, and that is another 8.3 ms. The card wants 10 ms at once, and
3 ms are held back for a fade. The rest is for pictures that come late. A lump of the European version is 20 ms long and swings the level by 10, and the 40 ms are enough for that too:
`Speaker` gets the length of a picture, so that it begins at the target with it. A card that takes smaller pieces gets a smaller target (30 ms and one piece).
If a picture comes too late for that, the target grows by 5 ms, by at most 30; it comes back by 5 ms in five minutes.

Behind that comes the way through Windows and the driver, about 20 ms on the laptop that was measured. The driver there offers no period but 10 ms.
In the device's own buffer one period waits. If the card runs dry once, because Windows has woken the thread too late, two periods wait there from then on. In five recorded sessions on one PC,
from one minute to two hours, that happened once in three of them and never in the other two. Two periods from the start would spare those one gap of some milliseconds, and all sound would come 10 to 15 ms later for everybody
(93.8 instead of 78.9 ms from the game to the ear, with a Sound Blaster Play! 3), so it is not done.

**When the game is late.** Each picture brings only its own sound, a sixtieth of a second, so a PC that needs 20 ms for a picture has a sixth too little of it. Silence
in between would be heard as stutter, many times a second. Instead, the end of what waits is played once more: `once_more()` goes back by 8 to 20 ms, to the
place that is most like the end (the sum of the products over 10 ms, for every distance), and fades from one into the other. A tone goes on without a seam, and the pitch
stays. So a game that runs at 80 % has sound that takes longer by a quarter, and one late picture is not heard at all. It costs 0.1 ms each time. While this happens
nothing is learned about the clocks. When 55 ms have been played once more and still nothing new has come, the game stands still, and there is silence.
A sound that has just ended does not come back: the silence behind it (2 ms are enough) stays, for each side by itself, because on the other one something else may go
on. If it was only a pause between two beats, the next one is missing, as it would be in a gap.

**Other speeds.** When the player has chosen another speed, `stretch()` puts the sound together from pieces of 20 ms. Each begins up to 20 ms later than it is due, where
10 ms of it look most like what follows the piece before, and a fade of 10 ms leads into it. How far apart they lie goes by the pace at which the game's sound really comes, so
a PC that is slower than the wish has no holes. What waits already is cut as well, so the new speed is heard at once; back at 100 % one more such fade leads into the plain
samples. The pitch stays. It costs 0.06 ms for each 10 ms of sound.

**Gaps.** The last 2.7 ms are held back. If nothing new has come and nothing may be played again, they fade out, and when enough waits again it fades in.
Samples are left out only in silence, or behind a fade: when more than 100 ms too much waits, or 20 ms in the half second after the card had a gap.
While nobody can hear the sound, as in the port's menu, neither gaps nor repeats are counted.

**Devices.** The default device of Windows, with its own rate and format (float, 16, 24, 32 bits; one speaker to eight). When another one is chosen,
the sound fades out on the old one and starts on the new one. Without a device the sound is thrown away and the game runs on; a
new one is taken when Windows announces it, or at the latest after two seconds. A DualSense by cable is a sound device too, and Windows may choose it.

**Volume.** 0 to 100 as on a slider: the square of it is the factor. 0 and mute are exactly zero.

## Settings

`ae3-port.ini` holds everything that a player may change: disc image, memory cards, date, log folder, sound, picture, controllers and keys; and, at the end, the options of the
command line that are for tests. It is written with explanations if it is not there. After that only single values are ever changed: `disc`, when the program has asked for the image
(`Settings::remember_disc`), and what the player chooses in the port's menu (`Settings::save_changes`) or in the launcher. Both functions read the file again, change only these lines, write
the new text into `ae3-port.ini.saving` and put that in the place of the old file. While one program has this second file open, no other one saves: the launcher keeps to that as well. If the
file is busy they try again for a second, and one that cannot be read stays as it is. A line that is not understood is ignored and named:
`line 4: volume has to be a number from 0 to 100, not "loud"`. A key that stands at two buttons presses both, and is named as well.
Notes begin with `;` or `#`. They can stand in a line of their own and behind a value that is a number, a yes or no, or one of a few words. Behind a path or another text there can be none,
because folders may have such names; a text in quotes ends with the second one.

`disc` can be the American, the European or the Japanese version. `pal_disc`, `jp_disc` and what stands below them in the file are for the American one only, but for
`jp_disc`: mods can take files from that image with the European one as well, see `docs/regional-content.md`.

## Tests

```
cmake -S platform -B build/platform -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/platform
ctest --test-dir build/platform --output-on-failure -j 3
```

None of them needs a device or makes a sound; together they take about half a minute. `test_sound` also runs in parts: `filter`, `stop`, `slow`, `faster`, `slower`, `screens`, `speaker`,
and for the European version `european`, `european_slow` and `european_hours`.

`platform_input` checks all 65,536 stick positions with the game's own formula, and plays through some evenings with made-up controllers: two players who press the same at the same time, controllers that come,
go and fall silent, copies from other programs, two connections, and other threads that ask for the list meanwhile.
`platform_tempo` puts tones and noise through every change from one speed to another: no click, no hole, the same pitch, also on a PC that is slower than the wish.
`platform_comfort` compares the words, limits and usual values of the settings (`setting_words.cpp`) with what the file and the list for the launcher say.
The runtime test `program_recorded_input` records a two-player layout and a disconnect, then replays with the default settings.

Two programs try the real devices and are not part of the tests:
`try_speaker [seconds] [stall]` plays zeros on the default device and ends at once if a sample is not zero; with `stall` it holds the sound thread for 60 ms and later
says that another device was chosen. `try_pads [seconds] [rumble]` shows what the controllers send; with `rumble` the cross button and R2 drive the motors.

## Measured

Laptop with Windows 11, Core i7-11800H, Realtek sound (48,000 Hz, float, two speakers, 10 ms), Visual Studio 2026 (19.51), Release.

| | |
|---|---|
| Filter alone, 100 Hz to 16 kHz, to cards with 44,100, 48,000 and 96,000 Hz, speed 0.995 to 1.005 | pitch right to one part in a million, level within 0.1 dB, everything else more than 100 dB below the tone at speed 1.005, the only one printed (the test asks for 80 dB at all three) |
| 1000 Hz through the whole stream, one minute, 60 Hz screen, speed moving | 999.7 to 1001.1 Hz, everything else at least 62 dB below in pieces of 50 ms (most of it is the change of the speed itself) |
| One simulated hour, clocks 0.1 % apart, both directions | no gap; the average moves at most 11.2 ms from 40 while the difference is learned, and ends at 40.0; speed at most 0.12 % |
| Ten simulated minutes: screens with 60 and 144 Hz, 3 ms late, one picture in 100 together with the next | no gap |
| The same with 6 ms late and one in 50 | a little is played again 3 times, then the buffer has grown |
| The European version: one hour as above; ten minutes on screens with 50, 59.94, 60 and 144 Hz, 3 ms late | no gap, nothing played again; the average moves at most 13.2 ms from 40 in the hour and ends within 2 of it, and stays between 24.4 and 55.6 where the clock of a 50 Hz screen slides past |
| Twenty seconds at 97, 90, 80, 65 and 50 % of the speed, 440 Hz, cards with 48,000 and 44,100 Hz | no gap; the tone stays within 0.6 % of its pitch and 0.02 dB of its level, everything else at least 40 dB below it. A chord at 80 % is within 0.02 dB of its level at full speed, noise within 0.03 |
| One picture late by 20, 40 and 60 ms, 40 times each | no gap, and no step larger than in the tone itself; at 80 ms 31 of 40 have a short one |
| The game stops for 100 ms | silent for 50 ms, no step larger than in the tone itself (0.028; a cut would be up to 0.49) |
| Real card, ten minutes, volume 0, made game on a made screen with 60 Hz | 605 seconds without a gap of the game or of the card, nothing left out or lost. From `push` to the ear 59.1 ms on average (50.2 to 70.9 with the slow swing of a 60 Hz screen), of it 40 here and 20 in Windows and the driver. Speed -0.042 to +0.115 %. Longest `push` 0.048 ms. 0.2 % of one core |
| Real card, sound thread held for 60 ms | the gap is noticed, and a second later the delay is back to 70 ms |
| Real card, another device chosen (simulated) | the device is opened again, playing within a second |
| Reading both pads, nothing connected | 0.005 ms on average, 0.27 ms at most in 309 pictures |
| Search for controllers, nothing connected | device list 0.12 ms, at most 0.56; an empty XInput place 0.03 ms |

The port builds this library with clang, together with everything else (`runtime/CMakeLists.txt`). On its own, with the tests, it builds with Visual Studio's compiler too.

## What was tried with real devices

Two people have played with a DualSense, for more than eleven hours in all, and one of them also with the keyboard. A Switch 2 Pro Controller on Windows 11 returned calibration and USB reports. Its motion sensor registered both
low and high frequency pulses in a diagnostic build. To check the mapping, run `try_pads 60 rumble` and press B and ZR separately.
Check both sticks, unplug and reconnect, then try a second controller. Those steps still need a physical test. The
reports are built from public descriptions, and the tests are made from the same descriptions, so a mistake in them would not show. To try with
`try_pads 60 rumble`: DualSense and DualShock 4 by cable and by Bluetooth, an Xbox controller by cable (it must appear once), Steam and DS4Windows beside a real controller (its copy must not become player 2), unplugging in the middle of a rumble,
and the feeling of the sticks' corners. On the sound side: a card with another rate than 48,000, a real change of the default device, and headphones by Bluetooth.

## Credit

- reape3 (GPL-3.0), `ps2_pad.cpp`: the idea that the controller somebody uses is the right one, not the first in the list, because an empty virtual one often comes first.
  Its sound buffer (`ps2_spu2_playback.h`) was read; it stretches time by overlapping pieces. At the usual speed this one plays a little faster or slower instead, and
  at other speeds it overlaps pieces too, by a published method (WSOLA, see `CREDITS.md`). No code was taken.
- SDL's Switch 2 driver describes the USB commands, calibration, input layout and rumble encoding. See `CREDITS.md`.
- The Linux driver `hid-playstation.c` and SDL describe the reports of Sony's controllers. No code was taken.
- SDL's XInput driver: the function that tells which slots are Steam's. No code was taken.
- PCSX2 and DuckStation: that a DualShock 2 reaches the corners.
