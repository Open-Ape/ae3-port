# Making mods for ae3-port

This page is for you if you want to change something in Ape Escape 3 and have never done that before. It begins with a picture, for which a drawing program is
enough, and it ends with changing what the game does.

A mod is a folder with pictures, numbers, files or program code, and with a small text file that says what it is. The port lays all of that over the game when
it starts. The image of your disc is never changed, and a start without the mod is as it was before.

| You want to change | What it takes | |
|---|---|---|
| a picture: a button, a sign, a costume | a drawing program | [2. A picture](#2-a-picture) |
| a number: how fast, how high, how many | a text editor | [3. A number](#3-a-number) |
| a place: its fog, its weather, what stands there | a text editor | [4. A file](#4-a-file) |
| anything else that the game does | a little C, and a free compiler | [5. A function](#5-a-function) |

Then come [6. Trying things out](#6-trying-things-out), [7. Giving a mod to others](#7-giving-a-mod-to-others),
[8. What program code can do on a PC](#8-what-program-code-can-do-on-a-pc), [9. When something does not work](#9-when-something-does-not-work) and
[10. What cannot be done yet](#10-what-cannot-be-done-yet).

**Two things first.**

- **What you give to others has to be your own work.** The pictures, sounds, texts, scripts and models of the game belong to the people who made it, also after
  you have enlarged them, colored them anew or changed a few words in them. Look at them on your own disc and learn from them, but no file of the game may be in
  a mod that you share.
- **Program code can do everything on a PC that you can do there yourself:** read, change and delete files, and use the internet. That goes for the mod that you
  make, and for those of others that you try. [Chapter 8](#8-what-program-code-can-do-on-a-pc) has more about it.

---

## 1. What you need

1. **The port**, version 0.1.4 or newer, on a PC with Windows 10 or 11. Whoever plays with the Open-Ape launcher has it already. Without the launcher, unpack its
   zip file from [the page with all versions](https://github.com/Open-Ape/ae3-port/releases) into a folder.
2. **The image of your disc**, an `.iso` file, the same one as for playing. It can be the American, the European or the Japanese version of the game.
3. **Python**, version 3.12 or newer. It is free. Open *Terminal* or *Command Prompt* from the start menu, and type this line and the Enter key:

       winget install Python.Python.3.14

   Then close that window. Only one that you open later knows the new program.
4. **The kit**, `ae3-modkit-0.1.4.zip`, from the same page as the port and with the same number. Unpack it into a folder of your own, for example
   `Documents\ae3-modkit`. Below `C:\Program Files` it does not work, because Windows lets nobody write there.

A compiler is needed for chapter 5, and for nothing else.

Now open the folder of the kit in the Explorer, click with the right mouse button on a free place in it, and choose *Open in Terminal*. (On Windows 10: click into
the line at the top with the name of the folder, type `cmd` over it, and press the Enter key.) All commands on this page are typed there. The first one shows what
there is:

    python modkit

If the Microsoft Store opens, use `py` instead of `python` throughout this guide.

**Only try code you trust.** Running `python modkit try` gives the mod permission to run code without another prompt.
The game uses separate settings and saves in `try\` by default. The mod can still read, change or delete your files.

| In the folder | |
|---|---|
| `README.md` | this page |
| `FORMATS.md` | the exact description of every file of a mod, for looking things up |
| `examples\` | the port's three mods and three examples, with their source. `arrow-cursor`, `higher-jumps` and `more-chips` are small and made to be read. `python modkit try higher-jumps` starts one |
| `modkit\` | the kit itself |
| `mods\` | your own mods, as soon as there is one |
| `try\` | settings, saves and the log of the starts with `try`, from the first one on |

---

## 2. A picture

    python modkit new my-picture --kind picture
    python modkit try my-picture

The first line makes the folder `mods\my-picture` with a mod that works already. The second one starts the game with it. After about half a minute the game asks
its first question, and where it has a hand beside the answers, there is an orange arrow now. Close the window of the game, and the terminal says how many
pictures of your mod were used:

    Mod my-picture: 1 of 1 picture was used

The kit finds the port and the disc that the launcher knows. If there is none, it asks once and remembers the answers in `modkit.ini`. You can also name both on
the command line:

    python modkit try my-picture --port "C:\Games\ae3-port" --disc "D:\Games\my disc.iso"

The mod has two files. `mod.json` says what it is, and beside each line there stands what the line is for. The other one is the picture:

    mods\my-picture\mod.json
    mods\my-picture\textures\3f7baaf18d221d12e1251ef2813cdf25-64x40-t8 arrow.png

Open the picture in your drawing program, paint something else, save it, and start the second command once more. That is all it takes.

**The name of a picture says which one of the game it replaces.** You never have to make up such a name. This starts the game without any mod and writes down
every picture that it shows, each with its right name:

    python modkit textures

Play until you have seen the picture that you want to change, and close the window. Open the folder `textures\us` of the kit in the Explorer (`eu` or `jp` for the
other two versions). It has a folder for each place of the game, such as `seaside_a` for the first stage, with the pictures that came up there first. What came
before all of them, like the title, lies beside these folders. With large symbols and sorted by date you find yours. Copy it into the folder `textures\` of your
mod, and paint your own over it. What stands in its name behind a blank is only for you, so `… arrow.png` can also be `… my hand.png`.

- **Its size** is the one in the name, or exactly 2, 3, 4 and so on up to 16 times as much in both directions. For `64x40` that is 128x80, 192x120 or 256x160. The
  larger it is, the sharper it looks on a large screen. The name stays as it is.
- **It is clear where your picture is clear.** Save it as a PNG file with 8 bits for each color, which is what nearly every program does. Let the colors go on for
  a little behind the edge of a leaf or of hair, also where nothing is to be seen: the graphics card mixes neighbors, and another color shines through as a thin
  line there.
- **Its edges have to fit** where the game repeats a picture, on a floor, a wall or a fence: the left one to the right one, and the upper one to the lower one.
- **The same picture in other colors.** Sometimes the folder has a picture several times, each with 16 more digits behind the `t8` or `t4`. The game shows it in
  several colors then, and each file is for its own ones alone. If one picture shall serve for all of them, take these digits out of its name.
- **What does not appear in the folder cannot be replaced yet:** the letters of the texts, films, and a few pictures that the game sends in pieces.
- **What `textures` has written is the game's.** In a mod such a file does nothing before you have painted on it, and `zip` does not take it.

**Many large pictures** need memory of the graphics card: 1024x1024 takes 5 MB, and all mods together may have a quarter of the card, or 256 MB if that is more. What
does not fit in is shown as in the game. A DDS file with BC7 takes a quarter as much and looks nearly the same; both of its sides have to be multiples of 4. Such files
are made by [texconv](https://github.com/microsoft/DirectXTex/wiki/Texconv), a free program of Microsoft (`winget install Microsoft.DirectXTex.Texconv`), here from
all pictures in a folder `painted` of the kit:

    texconv --ignore-srgb -f BC7_UNORM -m 0 -o mods\my-picture\textures painted\*.png

[FORMATS.md, section 7](FORMATS.md#7-textures), has all the rules.

---

## 3. A number

To make and check your first number mod without starting the game, skip to **Which numbers are there?** below.
The commands with `try` start the game.

    python modkit new my-number --kind number
    python modkit try my-number

With this one you jump half as high again. Two text files make it. In `mod.json` there is a setting, which is what the player can choose in the launcher:

```json
"settings": [
  { "key": "height", "kind": "choice", "name": "How high", "usual": "higher",
    "choices": [["higher", "Half as high again"], ["double", "Twice as high"], ["triple", "Three times as high"]] }
]
```

`values.json` changes both jumps. Here is the entry for the first jump.

```json
[
  { "at": "00697770", "kind": "f32", "was": 131.868,
    "is": { "$height": { "higher": 161.5, "double": 186.5, "triple": 228.4 } },
    "about": "how fast a jump begins" }
]
```

For a `try`, a setting stands on the command line:

    python modkit try my-number --set height=triple

**Which numbers are there?** The people who made the game had a menu of their own, in which they tried out how the player moves. Its words are still in the game,
and `find` looks for them on your disc. The first time, replace the example path with the path to your ISO. Keep the quotes.

    python modkit find speed --disc "D:\Games\my disc.iso"

The kit remembers the disc in `modkit.ini`. If it already knows your disc, `python modkit find speed` is enough.
If it says nothing has "speed" in its name, give it the ISO path as shown above.

It prints lines like these. `run` is running, and `swm` is swimming:

    "run.speed.XZ" with 0069765C = 0, 00697660 = 10, 00697664 = 0.01, 00697668 = 77.92199
    "swm.speed.XZ" with 0069789C = 0, 006978A0 = 10, 006978A4 = 0.001, 006978A8 = 65.934

Each has four numbers with their addresses, the places where they stand: the smallest and the largest one that the menu offered, a step, and at the end the one
that the game uses. Ask for the last address:

    python modkit find 00697668

    00697668, D_00697658 + 0x10, the game calls it "run.speed.XZ"
        American 00697668, European 00697A28, Japanese 00675898
        On your disc: 77.92199
        In values.json: { "at": "00697668", "kind": "f32", "was": 77.92199, "is": 77.92199 }

Copy just the part from `{` through `}` on the last line. Put it inside the square brackets `[ ]` in `values.json`.
Separate entries with a comma. Change `is` to the value you want and leave `was` alone.

**A whole mod of your own.** This makes the folder:

    python modkit new faster-run --kind number

Write this into its `mod.json`, in place of what is there:

```json
{
  "format": 1,
  "id": "faster-run",
  "name": "Faster run",
  "version": "1.0.0",
  "author": "your name",
  "about": "You run faster than in the original.",
  "game": "ape-escape-3",
  "changes": "progress",
  "settings": [
    { "key": "speed", "kind": "number", "name": "How fast you run", "from": 80, "to": 110, "step": 10, "usual": 100,
      "about": "The original has 78." }
  ]
}
```

and this into its `values.json`:

```json
[
  { "at": "00697668", "kind": "f32", "was": 77.92199, "is": "$speed", "about": "how fast you run" }
]
```

`"$speed"` stands for the setting whose `key` is `speed`. Replace `your name` with your name or nickname.

To check the mod without playing, use the folder that contains `ae3-port.exe`. The kit remembers it too.

    python modkit check faster-run --port "C:\Games\ae3-port"

Look for `it fits` beside your disc. If you skipped `find`, add `--disc "D:\Games\my disc.iso"` with your own path.
To make a local zip, run this command from the kit folder.

    python modkit zip faster-run

You should see `mods\faster-run-1.0.0.zip`. Before sharing it, test the mod in the game as described in chapter 7.
To play with the usual speed setting or with a different one, use one of these commands.

    python modkit try faster-run
    python modkit try faster-run --set speed=110

- **`at` is always the address in the American version.** The port knows where that is in the other two, so the mod works with all three discs.
- **`was` is the number that the game has.** The port compares it with the disc first. If it differs, the mod is left out. The same number can stand at many addresses, so check the address too.
- **`kind`** is `f32` for a decimal number. Whole numbers are `s32`, `u8` and others; `find` writes the right one.
- **Numbers can belong together.** `run.speed` is only a limit. How much speed the hero gains in each step is `run.accel`, at `00697680`, and with the game's own
  number there he never gets faster than about 113. Whoever wants more changes both.
- **Some numbers cannot be changed this way,** because they are part of a calculation. `find` and `check` say so and name the function. That is a case for
  chapter 5.

A setting is one of three kinds. [FORMATS.md, section 3](FORMATS.md#3-modjson), has the details:

| `kind` | The player gets | In `values.json` |
|---|---|---|
| `tick` | a box with a tick | `{ "$key": { "yes": 2.0, "no": 1.0 } }` |
| `number` | a number between `from` and `to` | `"$key"` |
| `choice` | a list | `{ "$key": { "low": 1.0, "high": 3.0 } }` |

**`changes` in `mod.json`** describes what your mod does. Each row assumes this is the only mod on and the player uses the default save settings.

| | |
|---|---|
| `look` | only how it looks and sounds. The normal saves are used |
| `play` | it changes how the game plays. The normal saves are used. The port copies them before, and the best times in them stay as they are |
| `mode` | Adds a way to play. Other stories stay as they are. The game uses your normal saves and copies them once before the first start. Best times work as usual. Settings take effect the next time you start the game. |
| `progress` | Gives items, unlocks content or skips parts of the game. Uses the shared folder for modded saves. |

The game uses one save folder for all active mods. If any is a `progress` mod or has `saves_apart` set to `true`,
the default folder for the whole session is `cards with mods`. See [how the port chooses a save folder](FORMATS.md#15-saves).

On regular saves, `play` keeps the old Time Attack records. The game still saves new results in Super Monkey Throw Stadium,
so use `progress` for a mod that changes that minigame.

---

## 4. A file

On the disc are a few thousand files: scripts, sounds, music, models, texts. A mod can bring a file of its own in place of one of them, or a new one.

    python modkit new my-file --kind file
    python modkit try my-file

Begin a new game and go to the first stage, Seaside Resort: fog lies over it. (Chapter 6 says how to get there with your own saves.)

The mod has one file, `files\stage\seaside_a\fog.luc`. In `files\` everything lies as on the disc, and `stage\seaside_a\` is the first place of that stage. The
file is a script in the language Lua, a text that you can open in any editor:

```lua
local before = setupArea

function setupArea(args)
    before(args)

    fog_param{
        name = "beach_fog",
        r = 0.85, g = 0.85, b = 0.9,    -- its color: red, green and blue, each from 0 to 1
        near_z = 20, near_value = 0,    -- up to a distance of 20 there is none
        far_z = 600, far_value = 0.9,   -- and from 600 on it hides nine tenths of what is behind it
    }

    -- A script makes a thing of the game in two steps: its settings first, below a name, and then the thing itself, with the same name.
    lua_param{ namespace = "beach_fog" }
    lua_param{ trigger_0 = "default", fog_param_0 = "beach_fog" }
    new_ent("FogSelector", { name = "beach_fog" })

    print("fog, and the player comes in at", args.spawn_tag)    -- "python modkit try" shows what a script prints
end
```

With `r = 1, g = 0.55, b = 0.25` it becomes an evening.

When the player walks into a place, the game runs every file of its folder that ends in `.luc`, in the order of their names, and then calls `setupArea`. The disc
has one in each place, `area.luc`, with a `setupArea` in it. So a new file that comes behind that one can go in front of this function, as `fog.luc` does, and the
script of the game stays untouched. Three things follow from it:

- **Add a file, and do not replace `area.luc`.** That one is a file of the game, which you cannot give to others, and only one mod at a time could replace it.
- **Give your file a name that no other mod will have,** for example that of your mod.
- **The name has to come behind `area.luc`.** The game goes by single characters, and capitals come before all small letters. With `Fog.luc`, `after-rain.luc` or
  `area-x.luc` your script is too early: `area.luc` then puts its own `setupArea` in the place of yours. The game does not notice that, but `check` and `try` say it.

**What a script can do.** The Lua of the game is version 5.0, and the usual library is missing: there is no `pairs`, no `type`, and no `string`, `table` or `math`.
In its place there are functions of the game:

| | |
|---|---|
| `print("here", x)` | a line in the log of a `try`, and nothing in the game |
| `fog_param{ … }` | the values of a fog, by name |
| `set_scene_eff("snow")` | the weather. `snow`, `rain` and `mist` have pictures only in places that have this weather in the game, as `snowfesta_a` has snow; elsewhere they look wrong |
| `get_random(6)` | a whole number from 0 to 5 |
| `get_sex_distinction()` | `"girl"` or `"boy"`: who plays |
| `get_game_round()` | 0 the first time through the story, 1 the second time |
| `lua_param{ … }` and `new_ent("…", { name = "…" })` | settings, and a thing of the game that has them |

`python modkit find script_ --all` lists all of them. `script_fog_param` there is `fog_param` in a script, and `python modkit find script_fog_param` leads to its
source, where you can see which words it knows. `python modkit find new_ent --all` shows what `new_ent` can make: the words behind `script_new_ent_`, for example
`FogSelector`.

**A mistake in a script does not stop the game,** and nothing on the screen tells you. If it is in your `setupArea`, only what stands behind it is missing. If Lua
cannot read the file, or the mistake is outside of a function, the game calls no `setupArea` at all, and the place is empty: no monkeys, and none of its things. So
look at what `try` prints:

    Mod what-scripts-say, field 10836: The script fog, line 9: attempt to call global `fogparam' (a nil value)

`what-scripts-say` is a small mod of the kit. `try` switches it on beside yours when yours has a script, and it never gets into the mod that you give away.

**The names of the other places** stand in the log. After a walk through a stage, look for `stage/` in `try\ae3-port.log`.

**What is on your disc** you see with `find`, and `unpack` writes it down:

    python modkit find seaside_a
    python modkit unpack us --only stage\seaside_a

The files are in `unpacked\us\stage\seaside_a` then. A `.pck` is a pack, and becomes a folder with the pictures and models in it. Without `--only` you get everything,
about 1 GB. The scripts of the game are compiled: you can read the words in them, but not the rest.

**To replace a file,** put yours at the same place of your mod: `unpacked\us\stage\seaside_a\text.bin` becomes `files\stage\seaside_a\text.bin`.

- Files in `files.us\`, `files.eu\` and `files.jp\` count for one version of the game only.
- For a new file the capitals count: the game asks for exactly the name that it knows.
- `.hd` and `.bd` with the same name are one sound bank, and `.mid` the music for it. Change them together.
- Larger files need more memory in the game. All files of a place together may be about 1 MB larger than those of the disc, and in the hub less than half of that.
  With more than that the game loads slowly, and with much more it stops, mostly soon after a line `the game wants …` in the log.
- Some sounds and letters have a place of a fixed size in the game. A file that is too long for it is left out, and `check` says so.
- The kit can open a pack, but it cannot make one yet. For a picture inside of a pack, chapter 2 is the better way.
- A copy of a game's file in which you have changed a few places is good for trying things out. It still is a file of the game, so `zip` does not take it.

---

## 5. A function

This needs the compiler of LLVM, which is free as well. The kit was made with this version:

    winget install LLVM.LLVM --version 23.1.5

You should have written a little C before. Everything else is on this page.

    python modkit new my-code --kind code
    python modkit try my-code

Now every chip that you pick up counts for five. This is the whole source, `source\chips.c`:

```c
/* Every chip that the player picks up counts for several: an example for mods with program code. "python modkit build" makes code\chips.o of it. */
#include "ae3_mod.h"

static s32 picked_up; /* since the start of the game. A mod can have variables of its own */

/* The game calls this function when the player has picked up chips: one, five or ten of them. AE3_WRAP goes around it. Now every such call comes here,
   and AE3_NEXT does what the game did before, with another number. */
AE3_WRAP(void, func_0033FCE4, (void *player, s32 chips))
{
    picked_up += chips;
    AE3_NEXT(func_0033FCE4)(player, chips * ae3_setting("times"));
}

/* This runs each time when an area of the game has been set up. The line goes into the log, with the name of the mod in front of it. */
AE3_ON(area, (const char *name))
{
    ae3_log("%s begins. So far %d chips were picked up, and each counts for %d", name, picked_up, ae3_setting("times"));
}
```

`try` makes `code\chips.o` of it, compares it with all three versions of the game, and starts. What the mod writes into the log appears in your window. If you only
want to know whether everything is right, there is a command that starts nothing:

    python modkit build my-code

**Where does `func_0033FCE4` come from?** All functions of the game have been written down in C and C++ by the project
[ae3-decomp](https://github.com/Open-Ape/ae3-decomp), and the port is built from that. Part of them have names. The others are called `func_` and their address in the
American version. There are three ways to the one that you need.

*By its name,* or a part of it:

    python modkit find chip

*By a number or a text* that you know from the game or from chapter 3:

    python modkit find 131.868

*By what happens.* This was the way to the chips. Start the game so that it notes when each function runs for the first time:

    python modkit try my-code --calls

Play up to the moment right before the thing happens for the first time, here before the first chip. Press **F9**, let it happen, and close the window at once. Then
ask what ran for the first time since you pressed the key:

    python modkit find --calls

    Since your last mark, at field 20900, these ran for the first time:
        20943 ChipItemManagerEntity_onTouch            void ChipItemManagerEntity_onTouch(void *self, void *visitor, s32 a, s32 index)
        20943 func_004D4CAC                            s32 func_004D4CAC(void *self, void *visitor)
        …
        20943 func_0033FCE4                            void func_0033FCE4(void *arg0, s32 arg1)
        …

Look at them one after the other. `find` gives you a link to the source of each, where you can read what it does, and the lines that go around it:

    python modkit find 0033FCE4

    func_0033FCE4, a function
        void func_0033FCE4(void *arg0, s32 arg1)
        American 0033FCE4, European 0033FFAC, Japanese 00337164
        https://github.com/Open-Ape/ae3-decomp/blob/…/src/m2c/0033/func_0033FCE4.c

    To go around it:

        AE3_WRAP(void, func_0033FCE4, (void *arg0, s32 arg1))
        {
            AE3_NEXT(func_0033FCE4)(arg0, arg1);
        }

Copy these lines into your source. They change nothing yet, so the game goes on as before, and you can add one thing after the other: a line with `ae3_log` that
shows the arguments, another number, a condition. To see every call of a function without any source, `python modkit try my-code -- --watch 0033FCE4` writes them
into the log, with the arguments and with who has called it.

**What there is for a mod.** [`ae3_mod.h`](../../tools/modkit/include/ae3_mod.h) is short, and explains all of it. The most important things:

| | |
|---|---|
| `AE3_WRAP(result, function, (arguments))` | goes around a function of the game. `AE3_NEXT(function)(…)` is what was there before. With its name alone the call would come here once more |
| `AE3_REPLACE(result, function, (arguments))` | takes its place |
| `AE3_ON(step, (void))` | runs before each step of the game. Other moments are `start`, `input`, `area`, `before_picture`, `after_picture`, `loaded` and `saved` |
| `ae3_log("…", …)` | a line in the log, written like `printf` |
| `ae3_setting("key")`, `ae3_setting_number("key")` | what the player has chosen, as a whole and as a decimal number. Ask where you need it |
| `ae3_keep(…)`, `ae3_kept(…)` | what the mod wants to know again at the next start, for each saved game |
| `ae3_file_read(…)` | a file from the folder `data\` of the mod |
| `ae3_field()` | television fields since the start, including pauses. The game runs at 59.94 pictures a second by default, with 50 only on the European disc at `fps = original` |
| `ae3_has_file("stage/asia_c/area.luc")` | whether the game has this file in this start. For a mod that takes files from the player's Japanese disc: [FORMATS.md, section 3](FORMATS.md#3-modjson), `from_disc` |

If your mod draws more things, ask for room for their commands in `start`. For example, `ae3_drawing_room(4 * 1024 * 1024)` asks for 4 MiB for each
picture. It returns the number of bytes available from the next picture on, or 0 if it cannot help. Ask for at most 8 MiB. All mods share the largest
request. The game's heap and the space for textures stay as they were.

You can call every function of the game, and use its variables. They have no names, only `D_` and their address: the number from chapter 3 is
`extern f32 D_00697668;`. If something is not declared yet, `build` says which line has to stand above, and you copy it. What a mod gets is the game and nothing of
Windows. For small things the game has functions of its own, such as `strcmp`, `strlen`, `memcpy`, `malloc`, `sinf` and `sqrtf`, and you use them like all the
others. The memory of your own variables is yours.

- **Time in the game.** Add up `game_pictureTime` (`D_00635488`, seconds per step) once per step in an update that stops when the game is paused.
  The European game can skip a call to `playTime_countFrame` at 60, so that function is unreliable as a clock.
- **Your code runs in the middle of the game.** It has to be done soon, and a loop that waits for something never ends, because the game stands still meanwhile.
- **A large array belongs outside of your functions.** Inside of them there is room for about 200 KB, and with more the game stops.
- **What a mod keeps.** Call `ae3_keep` at every `saved`, also if nothing is new, because the player can choose another place each time. `loaded` comes only with a
  saved game: a new one begins with `area`. Somebody can also save without your mod in between. Then what `ae3_kept` gives is older than the saved game.
- **Three versions.** The kit compares every function and variable that you use with all three. One that a version does not have, or that takes other arguments there,
  is a message with the line in your source. `AE3_WRAP_IF_THERE` is for a function that is missing in one of them, and `"discs": ["us", "eu"]` in `mod.json` for a mod
  that does without the third.
- **A structure by address.** For some structures, such as the 32-byte name in `func_0035B010` (SoundEffectManager_findRow), `find` shows `const void *`.
  Pass that pointer on unchanged, or copy the structure first, change your copy and give `AE3_NEXT` the address of the copy. The original belongs to the caller.
- **`#define AE3_EXACT`.** In a usual source, whole numbers, pointers and `f32` go in and out of the functions of the game. A few functions pass something else, for
  example an `f64` or a structure in a register. `find` and `build` say so, and then the first line of your file has to be `#define AE3_EXACT`. The kit builds it as the
  game itself was built, once for each version. The game's compiler took nearly everything, and this one does too: what stops a usual source is often only a remark
  there, so read those.
- **Some functions are closed,** because the port does their work itself. A mod can call them, but not change them.
- **The messages of `build` have three parts:** the file with the line, what is wrong, and what to do about it. Begin with the first one. The others are often gone
  after that.

### From the player's Japanese disc

The Japanese disc has places that the American and the European one do not have, `asia_c` for example, a room of the stage `asia`. Its files are the game's, so no mod
can bring them. But a mod can name them, and the port takes them from the image that the player has made of his own Japanese disc. Here is the whole `mods/my-place/mod.json` for a try.

```json
{
  "format": 1, "id": "my-place", "name": "One more place", "version": "1.0.0",
  "game": "ape-escape-3", "changes": "play",
  "from_disc": { "disc": "jp", "files": ["stage/asia_c"], "what": "One more place" }
}
```

`python modkit find asia_c` shows which discs have it. The files alone change nothing yet, because the game only goes to the areas in its own list. This source adds
the place there, and leads the player into it for a try, a little after the first stage has begun:

```c
#include "ae3_mod.h"
#include "world_info.h"

extern void *func_0036D6F4(void *list, const char *name);              /* looks for a name in a list of the game */
extern void func_0036D610(void *list, const char *name, void *entry);  /* adds one to it */
extern void func_002082CC(const char *area, const char *door);         /* leads the player to a door of an area */
int strcmp(const char *a, const char *b);

/* The game compares such names as whole numbers. So each of them is 32 bytes long, with zeros behind it, and lies at a multiple of 16. */
#define NAME __attribute__((aligned(16)))
static char area[32] NAME = "asia_c", stage[32] NAME = "asia", door[32] NAME = "player_default";
static struct { char name[32], music[32], sounds[32]; u8 pictures; char *note; void *stage; } place NAME = {"asia_c", "s_25", "none", 0, ""};  /* an AreaInfo */
static s32 steps;

/* The game reads its list of stages and areas here, once at its start. */
AE3_WRAP(void, func_00290C64, (void))
{
    AE3_NEXT(func_00290C64)();
    if (!ae3_has_file("stage/asia_c/area.luc") || func_0036D6F4(&D_00772748.areasByName, area))
        return; /* the player has no such image, or the game knows the place: with the Japanese disc it does */
    place.stage = func_0036D6F4(&D_00772748.stagesByName, stage);
    func_0036D610(&D_00772748.areasByName, area, &place);
}

AE3_ON(area, (const char *name))
{
    steps = strcmp(name, "seaside_a") == 0 && ae3_has_file("stage/asia_c/area.luc") ? 300 : 0;
}

AE3_ON(step, (void))
{
    if (steps && --steps == 0)
        func_002082CC(area, door);
}
```

- **`build` has a word to say about `func_0036D610`,** because other lists of the game go into the save. The one of the areas does not.
- **Ask with `ae3_has_file` before you lead somebody there.** Without the files the game stops at a place that it cannot find. If a mod is nothing without them, write
  `"needed": true` behind `what`. Then it is left out for a player without that image, and he reads why.
- **The kit has to know your image of the Japanese disc.** `check`, `try` and `zip` then hand it to the port. Name it once, as every other one:
  `python modkit check my-place --disc "D:\Games\my japanese disc.iso"`. Try the mod without it too: put `-- --jp-disc none.iso` behind `try`.
- **Name only what you need,** and what belongs together in one path. [FORMATS.md](FORMATS.md#3-modjson) has the rules, in the sections 3 and 6.

If your code makes the game stop, `try` says in which function that was, and how the game got there. Here a mod has asked for the mood of a monkey before there was
any:

    The game has stopped: it reads 0x00000004 through a null pointer. That was in the mod "Monkey moods".
      Function: ae3_on_area (mod monkey-moods) +0x3
      Called by, the last one first:
        func_0022D7B4 (moments.o of the port) +0x4A
        004DDFA4 func_004DDFA4 (src/m2c/004D/func_004DDFA4.c) +0x1C3

---

## 6. Trying things out

`try` builds the mod if it has source code, checks it and starts the game. This command gives the mod permission to run code for that session.
The game normally keeps its settings and saves in the kit's `try\` folder. That folder does not limit which files the mod can access.

- **Your own saves.** Begin with them if the place that you need comes late in the game: copy the folder `cards` into `try\`. You find it beside `ae3-port.ini`, with
  the launcher that is `Documents\Open-Ape\Ape Escape 3`. If your mod is `progress`, the copy has to have the name `cards with mods`.
- **Faster.** Hold **Tab**, and the game runs faster. **F1** opens the menu of the port. Under **Mods** you can see which settings your mod got this time.
- **The log.** The lines about your mod appear in your terminal. The whole log is `try\ae3-port.log`, until the next start.
- **Another version of the game.** If you own several discs, name the one that you mean. The kit remembers all of them:

      python modkit try my-picture eu --disc "D:\Games\my european disc.iso"
      python modkit check my-picture

  `check` runs the port without starting the game. It checks the mod against each disc the kit knows.
- **Without a window.** Behind a lone `--` stand options for the port itself. This plays nothing, runs as fast as the PC can, stops after 3,000 pictures of the
  television and writes every 500th of them into a folder:

      python modkit try my-picture -- --draw hidden --fields 3000 --pictures seen --every 500

  [The page about the program](../../runtime/README.md) has all options.

---

## 7. Giving a mod to others

1. Write into `mod.json` who has made it and what it does, in a sentence or two. `page` can be a link. A `README.txt` is for everything else. A `picture.png`, up to
   512x512, is for the page where you offer the mod: the launcher does not show it yet. The `id` stays the same for ever, and `version` goes up with each new version.
2. Try it once more from a new game, and with the settings that you never use yourself.
3. Pack it:

       python modkit zip my-picture

   That makes `mods\my-picture-0.1.0.zip`. It is the same mod that you have tried, with its source if it has code, so that others can read it.
4. Whoever has the launcher drops this file onto its window, or takes *Add a mod…* on its page *Mods*. Without the launcher, take only
   the mod's own folder from the zip and put it in `mods` beside `ae3-port.ini`. Keep your own settings and [`list.json`](FORMATS.md#4-listjson).
   Switch the mod on in that list. For a mod with code, first check that you trust its author. Copy the line `id = code_sum` from *Code sum* on the game's
   *Mods* page or from the log into [`[allowed code]`](FORMATS.md#5-sums) in your settings file. If the code changes, check it again before replacing that line.

`zip` compares your files with those of your disc and refuses the ones that are the game's. It cannot see everything. A picture that you have drawn over the original
is not on the disc, and yet it may still be the picture of somebody else. That part is up to you.

---

## 8. What program code can do on a PC

A number can also tell the game which of its own functions to call. A wrong number can make it stop or spoil a save.
The files in `code\` are a program, and it runs with the rights of the person
who plays. It can read their documents, change and delete files, start other programs and use the internet. Neither the port nor the launcher nor this kit can see from
outside whether a mod does that, and nobody at Open-Ape looks at the mods of others. So nobody can tell you that a mod with code is harmless.

The launcher asks before running code in a mod you add and asks again if the code changes.
With `python modkit try`, the command itself grants permission for that run. There is no second prompt.

- Only run code from people you trust.
- Include the `source` folder so others can read and build your mod. Describe anything it does outside the game.

---

## 9. When something does not work

| | |
|---|---|
| `python` is not known, or the shop opens | Python is missing, or the terminal is older than the installation. Open a new one, or type `py` in place of `python` |
| `mod.json, line 5: Here something is wrong. Mostly a comma is missing at the end of the line before, or a bracket.` | Look at the end of line 4 first. Texts need quotation marks at both ends |
| `It does not fit the American version: at 00697668 there is 77.92199, not 78.` | `was` has to be the number that the game has. `find` with this address shows it |
| The picture of the game is still there | Is the name of the file still the one that `textures` wrote, up to the first blank? Is the size 1, 2, 3 or more times the one in the name? Have you painted on it? `python modkit check my-picture` (use your own mod ID) says what is wrong with a picture, and so does the terminal when the game has ended |
| Nothing happens with a new file | The game does not look for this name. Scripts are only run in the folder of a place, and the capitals have to be right |
| Nothing happens with a script | Write `print("here")` above everything else in it, and look for this word in what `try` prints. Without it the game has not run your script: is it in the folder of the place where you were? If it has run, does its name come behind `area.luc` (chapter 4)? |
| A place is empty, without its monkeys | A mistake in a script, outside of its functions (chapter 4). `try` prints the line |
| `clang is not here` | See the beginning of chapter 5, and open a new terminal after the installation |
| The game runs, but your function never does | Put an `ae3_log` into it, and look with `-- --watch` whether the game calls it at all |
| `It was made for an older version of the port and has to be built again.` | Take the kit of the same version as the port, and `build` |

For help, visit [Discord](https://discord.gg/NeUzz78wzC). You can [report a problem with the kit or this guide](https://github.com/Open-Ape/ae3-port/issues).
Keep the full Python traceback private, even if the kit asks for every line. Report the exception type, the kit version in
`modkit\version.txt` and the steps that led to the error. Remove personal details and file paths before sharing anything else.

---

## 10. What cannot be done yet

The interface for program code has the number 0, which means that it is on trial. A mod with code can need a new build for the next version of the port. Pictures,
numbers and files are not affected by that.

These things are wished for, and nobody can do them yet:

- packs (`.pck`) made with the kit
- a script that knows the settings of its mod, and program code that adds something right before or behind `setupArea`
- reading a file of the player's own disc from program code
- settings that change while the game runs, and own pages in the menu of the port
