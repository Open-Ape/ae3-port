# platform: controllers, sound, settings

Everything between Windows and the port that is neither picture nor file. Only Windows' own libraries are used.

| File | What |
|---|---|
| `pads.*` | `Pads`: what the program uses. The two pads of the console, from whatever is plugged in, and the keyboard |
| `pad_state.*` | A pad's state in 8 bytes; the form of the sticks, the triggers, and the way into `ae3::Pad` |
| `switch2.*`, `switch2_setup.h`, `switch2_controllers.*` | Nintendo Switch 2 Pro Controller over USB. WinUSB starts reports, HID carries buttons, sticks and rumble |
| `sony.*` | The reports of DualSense and DualShock 4 as bytes, both ways, by USB and Bluetooth |
| `sony_controllers.*` | Finds and opens these two; a thread for each one waits for its reports |
| `polled_controllers.*`, `gaming_input.cpp` | Xbox controllers (XInput), and all others that `Windows.Gaming.Input` has a layout for |
| `motors.h`, `ports.h`, `controller.*`, `keyboard.*` | When rumble starts and stops; who is player 1; what all controllers have in common; the keys |
| `speaker.*` | `Speaker`: what the program uses. The thread that feeds the sound card |
| `sound_stream.*` | The buffer between the game's clock and the card's: speed, filter, fades. Knows neither device nor clock |
| `wasapi.cpp`, `sound_format.*`, `sound_device.h` | Windows' side of it, and the card's format |
| `settings.*` | `Settings`: the file `ae3-port.ini` |
| `tests/` | See below |

## How the program uses it

```cpp
auto settings = platform::Settings::load(folder / "ae3-port.ini"); // show settings.complaints to the player
platform::Speaker speaker(settings.volume / 100.0, settings.mute, platform::make_windows_sound, 1001.0 / 60000); // seconds of a picture; 1.0 / 50 with the European version
platform::Pads pads({.keys = settings.keys, .in_background = settings.controllers_in_background});

// ae3::Outside
ae3::Pad pad(unsigned port) override { return pads.read(port); }
void rumble(unsigned port, bool small, std::uint8_t large) override { pads.rumble(port, small, large); }

// after each picture
speaker.push(second_processor->take_sound());
```

- All calls belong to the game's thread and return at once. No device is asked in them.
- `rumble` has to be repeated: an order counts for one second. The game's pad driver sends the motors' values with every picture anyway.
- The window needs no connection to this. The focus is taken from Windows (the window in front belongs to this program), and
  the keyboard is read as it is at the moment, because `renderer::Window` only tells when a key goes down.
- `pads.names()` gives "DualSense, port 1" or "Xbox controller, press a button". `speaker.state()` has the device's name and the counters.
- A program without a window has no focus. It gets pads at rest, unless `Options::focused` says otherwise.

## Controllers

**Ports.** The first controller that sends something (a button, or a stick at least half way) is port 1, the next one port 2.
It keeps its port until it is gone. The keyboard always belongs to port 1 as well, so port 1 is always connected. A Sony controller
that is charged by cable while it plays by radio is there twice; its radio address shows that it is the same one, and it gets one port.

**Nintendo Switch 2 Pro Controller.** Connect it by USB and press a button. The driver matches only 057e:2069.
B, A, Y and X follow the positions of cross, circle, square and triangle. Minus and plus are Select and Start.
L and R are L1 and R1, ZL and ZR are digital L2 and R2, and the stick clicks are L3 and R3.
Home, Capture, C, GL and GR are unused. Bluetooth, Joy-Con 2 and the original Switch Pro Controller are outside this driver.

Windows must expose the gamepad on interface 0 and WinUSB on interface 1. The two paths are matched by their USB parent.
Setup waits until no old answer is on its way any more, and gives up after 16 of them. Then it asks one question after another. If an answer about the calibration is missing, it
gives up as well, because the late answer would be taken for the one to the next question. The next search, 0.7 to 5 seconds later, tries again. If an answer is missing then too, the
controller is used without the rest of its calibration: a stick that has told nothing gets the middle values. SDL does the same, but at once.
From the calibration come the centre and the travel of each stick, those of the user before those of the factory. The middle values are 2048 for both. Only 64-byte reports with ID 5 are accepted. The small motor drives the high
frequency and the large motor the low frequency on both sides. While active, the wave is refreshed about every 12 ms.

**Sticks.** The controllers of today move in a circle, so in a corner both axes stay short. A DualShock 2 comes (nearly) to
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

**Triggers.** Their way is the pressure of L2 and R2, from 30 of 255 on (Microsoft's threshold); below it they are not pressed. Every other
button gives 255. The game loads the driver without pressures (see `services/README.md`), so today it never sees them.

**Rumble.** The large motor gets the game's 0 to 255, the small one is on or off. It stops with the game's order, without the
focus, one second after the last order, and when the program ends in an orderly way. The order to stop is sent twice, because by radio one can get lost.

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

**Gaps.** The last 2.7 ms are held back. If nothing new has come and nothing may be played again, they fade out, and when enough waits again it fades in.
Samples are left out only in silence, or behind a fade: when more than 100 ms too much waits, or 20 ms in the half second after the card had a gap.

**Devices.** The default device of Windows, with its own rate and format (float, 16, 24, 32 bits; one speaker to eight). When another one is chosen,
the sound fades out on the old one and starts on the new one. Without a device the sound is thrown away and the game runs on; a
new one is taken when Windows announces it, or at the latest after two seconds. A DualSense by cable is a sound device too, and Windows may choose it.

**Volume.** 0 to 100 as on a slider: the square of it is the factor. 0 and mute are exactly zero.

## Settings

`ae3-port.ini` holds everything that a player may change: disc image, memory cards, date, log folder, sound, picture, controllers and keys; and, at the end, the options of the
command line that are for tests. It is written with explanations if it is not there. After that only one line is ever changed: `disc`, when the program has asked for the image
(`Settings::remember_disc`). A line that is not understood is ignored and named:
`line 4: volume has to be a number from 0 to 100, not "loud"`. A key that stands at two buttons presses both, and is named as well.
Notes begin with `;` or `#`. They can stand in a line of their own and behind a value that is a number, a yes or no, or one of a few words. Behind a path or another text there can be none,
because folders may have such names; a text in quotes ends with the second one.

`disc` can be the American, the European or the Japanese version. `pal_disc`, `jp_disc` and what stands below them in the file are for the American one only, see `docs/regional-content.md`.

## Tests

```
cmake -S platform -B build/platform -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/platform
ctest --test-dir build/platform --output-on-failure -j 3
```

None of them needs a device or makes a sound; together they take about half a minute. `test_sound` also runs in parts: `filter`, `stop`, `slow`, `faster`, `slower`, `screens`, `speaker`,
and for the European version `european`, `european_slow` and `european_hours`.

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
`try_pads 60 rumble`: DualSense and DualShock 4 by cable and by Bluetooth, an Xbox controller by cable (it must appear once), unplugging in the middle of a rumble,
and the feeling of the sticks' corners. On the sound side: a card with another rate than 48,000, a real change of the default device, and headphones by Bluetooth.

## Credit

- reape3 (GPL-3.0), `ps2_pad.cpp`: the idea that the controller somebody uses is the right one, not the first in the list, because an empty virtual one often comes first.
  Its sound buffer (`ps2_spu2_playback.h`) was read; it stretches time by overlapping pieces, this one changes the speed. No code was taken.
- SDL's Switch 2 driver describes the USB commands, calibration, input layout and rumble encoding. See `CREDITS.md`.
- The Linux driver `hid-playstation.c` and SDL describe the reports of Sony's controllers. No code was taken.
- PCSX2 and DuckStation: that a DualShock 2 reaches the corners.
