# runtime

The Windows program around the game image. [ARCHITECTURE.md](../docs/ARCHITECTURE.md), sections 3, 5 and 7, explains the design. It has
two parts: the image and the way in and out of it, which the [test board](../testboard/README.md) uses alone; and the console around the game,
with the program that starts it.

    ae3-port [--settings <file>]

Without anything else the program reads `ae3-port.ini` beside it (or in the folder above, where versions of the program can lie side by side, or the file that `--settings`
names; it is written with explanations if it is not there), opens the window and starts the game: with controllers, keyboard and sound ([platform/](../platform/README.md)). If the file names no
disc image, or one that is not there any more, the program asks for it and writes the answer into the file. What the file says can be said on the command line as well, and that comes first:

| Option | Meaning |
|---|---|
| `--disc <file>` | The image of the player's disc |
| `--image <folder>` | The compiled games: a folder for each version of the game, with the name of the program on its disc (`SCUS_975.01`, `SCES_536.42`, `SCPS_150.96`), and `game.elf` and `game.json` in it. The disc decides which one runs. A folder with these two files directly in it works as well, for the disc that they belong to. By default `image` beside the program |
| `--patches <folder>` | Corrected copies of functions that are wrong or missing in the image. They belong to one version of the game: `release.txt` in the folder says which, as `SCES_536.42`, and without that file it is the American one. With another disc nothing of them is used, and the log says so. By default `patches` beside the program, if it is there |
| `--cards <folder>` | Folder for memory cards. `card1` is always in its slot, `card2` if its folder is there. Without the option, and when `--disc` and `--image` are given, there is none. For mods that keep their saves apart it is the folder beside it with ` with mods` behind the name; a start for a test makes that one only if the normal one is there |
| `--date "2026-12-22 19:30:00"` | What the console's clock shows at the start: Japanese time, from which the game counts to its time zone. By default so that the game shows the time of this PC |
| `--card <text>` | Which graphics card draws: a part of its name. The fastest by default. `processor` is no card at all |
| `--mods off`, `--mods <folder>` | Without any [mod](../docs/mods/FORMATS.md) this time; or with those of another folder, which has to be there and has a `list.json` of its own. By default `mods` beside the settings file, and none when `--disc` and `--image` are given |
| `--without <id>[,<id>]` | These mods are left out this time. `-` leaves out none. In both cases nobody asks how the last start went |
| `--log <file>` | One line for each step of the game, with the console's time. At the end, why it stopped, with the functions on the stack of every thread |

`--settings-list json` prints the settings that a player can change in the port's menu, with their words, limits and usual values, and `--controllers json` the
controllers that are there and their buttons, until its input is closed. The launcher uses both.
`--version` prints the version, the number of the build and the page with the source; `--help` these options; `--write-settings <file>` writes the usual settings with their explanations.
`--check-mods json` prints what the program thinks of each mod that is there, for a launcher or another tool, and `--check-mods text` the same for a person. Neither starts the game.

Some settings in `ae3-port.ini` change how the game goes. All of them are off at first. For a manual replay, use the same ones as in the recording.

- Under `[game]`, `quick_station = yes` removes the simulated DVD wait for the space station's room sound banks (B through J). The log says "Space station room sounds load without the DVD wait" when enabled.
- `quick_transitions = yes` shortens virtual disc waits for the TV Station return cue, the first player pack, the stage selection UI and seaside sound banks. It is experimental.
- With `fps = original`, `steady_intro = yes` prevents a burst of double-speed updates at the start of a stage. If the first two display calls after stage setup are at least two fields apart, the game uses its own one-shot timing reset on the second call. Later delays follow the usual rules. At 60 and above this burst is always prevented.
- These three can change when the game accepts buttons. The log of each start names them, and going on after a stop uses them as they were then.
- With the American disc, `voices`, `dialogue`, `monkey_text`, `jp_costumes`, `ratchet`, `films`, `title` and `tape30` take something from the European or the Japanese one. [regional-content.md](../docs/regional-content.md) has the list. With another disc in the game they do nothing.
- Under `[picture]`, `kei_jacket = yes` adjusts Kei's normal jacket in the window and hidden renderer from the next start. The trial setting lifts the front over his knees and puts his dark undershirt behind the jacket where the two cross. The correction is limited and some poses may still clip. The Japanese model, software reference renderer and game animation stay unchanged.
- Under `[picture]`, `see_farther = no` selects Original (PS2), the default. Existing `yes` settings select Full detail. Resume to apply. Distant rigid scenery can stay visible inside the camera range. The port uses the texture for each piece and borrows a compatible lighting pass. Monkeys, including flyers, use the original shrink curve at 1000–1600 instead of 500–800. The model borrows the longer detail range for the frame. Giants keep their own rules. The extra scratch transfers finish immediately and the extra list bytes do not add transfer time. Visibility at the edges can still alter timing. Recordings remember changes to the range because sound and chance can differ. Photos can include the distant monkeys.
  A recording with a frame rate starts at the original distance unless it says `0 farther 1`. Later changes are `field farther 0` or `field farther 1` on the field where play resumes. Explicit inputs without a frame rate or switches use the current window setting. Recovery starts at the original range for old recordings until control returns to the player. See `program/distance.cpp`.

In the log of a player's start, `Slow field` reports each overrun of the field budget (16.7 ms, or 20 with the European disc), including the longest drawing step. At 50 ms the log also breaks down the individual steps. `Room load` reports gaps of more than two fields between game
display calls in the five seconds after an area sequence is opened. A loading screen can cause such gaps too.

**The disc image** is checked at every start: its size, and the program on it by its SHA-1, which takes a few hundredths of a second (`program/which_disc.h`). The American, the European and the
Japanese version run. Another version of the game, a demo, another game, a packed file or half an image end the start with a sentence that says what the file is. A program that starts the port with `--disc` gets the exit code 1 then.

| Exit code | |
|---|---|
| 0 | The player has closed the window, or did not want to choose a disc image |
| 1 | The game could not be started |
| 3 | The game has stopped, or has come to the end of a test |
| 4, 5 | This program had a mistake; it stood still |

Each start by a player makes a folder in `logs/` with the log, the pressed buttons (`buttons.txt`) and the memory cards as they were. With these three and the date in the log,
a run is repeated to the cycle:

    ae3-port --disc <file> --image <folder> --patches <folder> --cards <copy of cards> --date "<from the log>" --input buttons.txt --draw hidden --fields <n>

If mods were on that change the game, the second line of `buttons.txt` names them. Then `--mods <folder>` belongs to it, with the same mods and settings; with others the program refuses the file.
The other way round, buttons without mods and a start with some, it plays them and says in the log that the game can go another way.

**After a stop, or when the program was ended from outside** (no last line in the log), the next start asks whether to go on. It goes through the last start once more, without a picture and as
fast as it can, and the player takes over five seconds before its end (`program/again.h`). The disc has to be the same version as then: starts with another one are passed over.
If the settings that change the game, or the mods, are different now, the question says so, and the way back uses the old ones. This also works when the player has saved in between: the way back uses a copy of the memory cards as
they were, `cards.txt` in the folder of a start holds for each save the field and a sum of the card's contents, and the player's own folder takes over from the copy, without the game noticing,
if both hold the same then. If somebody has saved in another start since, the question is not asked. If the way back is closed before its end, the next start asks for the same start again.
If a mod of that start is gone, has changed or is left out now, nobody can go on, and the player reads why.

F1 opens the port's own menu, and the game stands still meanwhile: [comfort-menu.md](../docs/comfort-menu.md).

Alt+Enter fills the screen and goes back. F9 marks a moment: the game's picture goes into the folder of the start as `mark-<number>-field-<field>.png`, and the log gets a line
with the time, so that somebody who plays can say "at the second mark" when something looks or sounds wrong. The player's own brightness, colors, television look and smoother
ground are not in it, and neither is the menu.

For looking for mistakes. With one of these nothing appears on the screen, unless `--draw window` asks for it, and nothing can be heard:

| Option | Meaning |
|---|---|
| `--lose-card <field>` | At this field the graphics card is taken for lost, as when its driver starts anew |
| `--draw window` / `hidden` / `slow` / `none` | The window; the same without one, as fast as the PC can; the renderer's exact and slow way; nothing |
| `--input <file>`, `--record <file>` | Recorded buttons, and where to record them: lines with a field and the pad's bytes from then on, a second pad behind them. `chase.h` has a line that steers by itself, `world.h` those that write a text or `bytes` into the game's memory. `-` instead of the pad's bytes: this pad is not connected. If mods were on that change the game, the second line names them, and a start with other ones refuses the file |
| `--input -` | Another program steers, one field at a time, through standard input and output, and may read and write the game's memory (`program/steering.h`). [tools/story](../tools/story/README.md) goes through the whole game this way |
| `--coverage <file>` | Which functions of the game were called, and the field of the first call. A function is watched until then only, so the run stays as fast as it was and the same to the cycle. [tools/coverage](../tools/coverage/coverage.py) joins such files and prints a table by area |
| `--fields <n>`, `--seconds <n>` | Stops the game after so many fields, or so much time of this PC, with a report |
| `--pictures <folder>`, `--every <fields>`, `--pictures-from <field>` | Writes what the television shows as PNG files, without the player's settings for the picture. 300 fields between them by default |
| `--sound <file>`, `--memory <file>` | The sound as a WAV file and main memory at the end. If a mod has asked for more room for drawing commands, those bytes follow at their addresses in the first view |
| `--menu-test <file>` | Presses for the port's menu, by field, only with `--draw hidden` ([how](../docs/comfort-menu.md#tests)) |
| `--oddities stop` / `"go on"` | Whether the game ends where it does something that is not known here (see below). A test stops, a player's game goes on |
| `--watch <addresses>`, `--watch all` | Writes every call of these functions into the log; or, when the game stops, the last 60 calls of all functions: this shows who has destroyed a stack |
| `--profile <file>`, `--profile-from <field>` | Where the time goes, for the game's thread and (`drawing-<file>`) the one that draws |
| `--mod <folder>` | For makers of mods: the mod in this folder, which has to be there, is on, above all others, and its code runs without a question |
| `--jp-disc <file>` | For makers of mods: the image of the Japanese disc from which mods can take files, in place of `jp_disc` in the settings |
| `--textures-out <folder>` | For makers of mods: the textures that the game shows, as PNG files with the names that pictures in their place have to have |

**If the game stops**, the player gets a window with one sentence, what to send, and the path of the log. The log then ends with the last 200 calls of the kernel and of the second processor's
services, the registers, and the way through the functions of each thread by their names in the decompilation. The window also comes when a field takes longer than 10 seconds, when the game ends
itself (`exit`, `abort`: it never does while all is well), when this program itself has a mistake, when the disc image is missing or not complete, when Windows does not give the memory for the game,
and when an option or the settings file cannot be understood. When the player has closed the window, a field may take 3 seconds.

**The game waits without a limit**, as the console does, for a drive with the disc image or the memory cards that has to start or is away, and for a graphics card whose driver is being replaced. After two
seconds the window says what it waits for. This time does not count as standing still, and neither does time in which the PC sleeps or the whole program is frozen.

**The disc image may lie on a hard disk.** Such a drive needs 10 to 30 ms to get to a place, and a field that waits for it comes too late. The console's drive needs at least as long, and the game
waits for that anyway. So when a read begins there, another thread reads the same sectors and a megabyte more from the file, and Windows has them in memory when the game gets them (`DiscImage::expect`).
What the game reads, and when, does not depend on it.

**The game goes on** after everything that is no reason to end it: a register that is not modelled here, a value that nobody has seen yet, a drawing list with a mistake, a sound that is not possible, a null
pointer. `common/oddities.h` is the one place for that. A player's game does what the console does, or the least that is possible where that is not known (each place says which), and the log gets
one line for each place (`Goes on after this: ...`) and a count at the end. A test ends there with the same sentence. `--oddities "go on"` or `stop` chooses the other way.

The image and the way in and out:

| File | What |
|---|---|
| `memory.h` | The fixed ranges. `claim_address_space()` takes them, first thing in `main()` |
| `image.h` | Finds the image for the player's disc, reads `game.elf`, `game.json` and the player's program file. `Places`: where something lies in this version of the game |
| `jumps.h` | What stands at the PS2 address of each function: the row of what is called there. Writes the jumps and closes their pages |
| `call.h`, `call.S` | `call_game()` leads into the game, an entry point leads out of it. Everything that crosses goes through `call.S`, also the change from one thread of the game to another |
| `faults.h` | Faults with a report, the three kinds of wrong accesses that go on in a player's game, and ending a call into the game from outside |
| `instruction.h` | Carries out one instruction with a value that somebody else supplies |
| `loops.h` | Finds loops that wait for an interrupt, and breaks into them |
| `json.h` | A small JSON reader for `game.json` and the recordings |

The console:

| File | What |
|---|---|
| `clock.h` | The console's time and the picture clock, 60000/1001 fields a second or 50 for the European disc with `fps = original` |
| `kernel.h`, `kernel_calls.cpp` | Threads, semaphores, interrupt handlers; the table of kernel calls by PS2 address |
| `hardware.h` | The registers of timers, interrupt and DMA controller, VIF, GIF, picture chip and GS |
| `timers.h`, `dma.h` | The four timers; the ten channels |
| `graphics.h` | Where drawing lists go: copied, and on a thread of their own into the [renderer](../renderer/README.md#a-thread-of-its-own) |
| `sif.h`, `second_processor.h` | The connection to the second processor, and the contract for [services/](../services/README.md) |
| `log.h` | The log |
| `mods/` | Mods ([formats](../docs/mods/FORMATS.md), [how they get into the game](../docs/ARCHITECTURE.md#12-mods)): which of them run (`list.h`, `check.h`, `start.h`, `sums.h`), the reader for their files (`json_text.h`), files of the game (`files.h`), numbers (`values.h`), program code (`object.h`, `code.h`, `services.h`), saves (`cards.h`, `keep.h`, and `patience.h` for a file that another program holds for a moment) |
| `program/` | `ae3-port.exe`: start-up (`main.cpp`), settings and command line (`options.h`), disc image, date, pads and their recording (`world.h`), window and pace (`screen.h`), the thread that hands draws to the graphics card (`drawing_thread.h`), how far that card is behind and how fine a picture it can draw in time (`card_load.h`), the version (`version.h`), the first start and the check of the disc image (`first_start.h`, `which_disc.h`), files from a second disc (`regional_disc.h`), files of mods behind the end of the disc (`files_of_mods.h`), shorter waits and steady starts of stages (`stage_entry.h`), going on after a stop (`again.h`), message window and watchdog (`player.h`), what it waits for (`waiting.h`), speed table and profile, pictures, sound file, patches |
| `tests/` | Two tiny games (`game.c`, `console_game.c`), built as the real image is, and tests with them. `mods/` has made-up mods for the first one |

## Three versions of the game

The American, the European and the Japanese version are three programs, and [ARCHITECTURE.md](../docs/ARCHITECTURE.md), section 11, says how each gets its image. Here it matters in three places:

- **Which one.** `which_disc.h` reads the name of the program from the disc. `find_image()` takes the image with that name, from its folder in `--image`. If there is none, the program says so before the
  start gets a folder.
- **Addresses.** All addresses in this folder are the American ones, as in the names of the decompilation. `Places::here()` says where the same thing lies in the version that runs. The table for that stands in
  `game.json`, under `places`: from which American address on everything has moved, and by how much, for code and for data, and single functions that went another way. The answer 0 means that this version has nothing like it.
  Addresses in the log, and those for `--watch` and in recorded lines of `--input`, are those of the version that runs.
- **The picture.** `PictureClock::set()` selects both the television system and the field period before the game starts.
  Europe keeps 312.5 lines per field and a 512-line picture. The other releases have 262.5 and 448.
  The line timers, vertical blank, sound per field, controller, memory card and display pacing use the same clock.

### Frames per second

`[picture] fps` takes effect on the next start. The default `60` means 60000/1001 fields a second on every disc.
`original` restores the old timing, including 50 fields a second in Europe and the game's option of dropping
pictures after a slow frame. The other choices (`90`, `120`, `144`, `165`, `180`, `240`, `screen`) start from
the same simulation as `60`. Extra pictures belong to the renderer.

`program/frame_rate.cpp` watches the game's own functions through `Jumps`. The European build keeps the PAL screen
and selects the 60 Hz movement and clock calculations. Its films still decode at 25 pictures a second, on either
field, using the absolute elapsed time. Speech and motion streams already carry a 59.94 Hz timeline. Sound stays
at 48 kHz. The save clock retains its 50 Hz unit, carrying the fractional field between updates. Stage records
use the current step rate to convert to hundredths of a second.

`--record` writes `0 fps <value>` after the header and optional `0 mods` line. An explicit replay uses that rate.
Recovery keeps the recorded game clock. When both choices use 60 steps, the current setting decides how many
extra pictures to draw. Older files without a rate use `original`. Unknown rates stop playback with a message.

## Mods

What a mod may be, and every sentence about one, stands in [FORMATS.md](../docs/mods/FORMATS.md). Without mods nothing of this does anything, and the game gets the same bytes as ever.

A mod is a guest. Whatever is wrong with it, the game starts without it. So nothing in `mods/` throws because of what a file says: the mod gets a sentence and is left out, with those that need it. A start goes
through these steps, all on the thread that later runs the game:

1. The program of the disc is in the memory, as it was. `read_last_start()` and `advice_after()` (`start.h`) say how the last start with mods went, and whether the player has to be asked, before anybody looks into a mod.
2. `read_list()` (`list.h`): `find_candidates()` reads `list.json`, and `mod.json` of every folder (`mod_json.h`); only for those that are on it also looks at the files and works out their sums (`sums.h`). `choose()` decides who runs.
   `read_list_again()` does the same for the mods of an earlier start, when somebody goes on from there.
3. `check_against_game()` (`check.h`) compares numbers and code with the game. `--check-mods` goes through 2 and 3 as well, with each mod as if it were on, so it says what a start would do.
4. Program code gets its place in the memory (`code.h`). Only now is it certain which mods run, and with that which saves this start uses: the normal ones are copied, or the folder for saves with mods takes their place (`cards.h`).
5. The rest is with the owner of each kind: files (`files.h`), numbers (`values.h`), pictures (`replacements.h` in the renderer).

`StartFile` writes `start.txt` meanwhile. Each line is on the disk before the next step begins, because the next step can be the one that ends the program. In a player's start the log is opened only behind step 4. What is worth a
line before that goes into `List::remarks`, and what the player has to read about the list as a whole into `List::problem`.

An object file is read completely first (`object.h`), with every number in it checked, and only then gets a place from `0x04000000` on. `func_X` in a mod is the place of that function in the console's memory, so its calls go through the rows of the
other mods. Each service (`services.h`) is an entry point of its own for each mod, so the port knows who asks. After a stop `Code::blame()` says which mod it has to do with.

The first look at a mod with thousands of pictures takes some seconds, because Windows looks for viruses in each new file; afterwards `sums.txt` has their sums. 63 mods in 0.2 seconds, 50 mods with 2,000 pictures in 0.3.

To try a start that goes wrong without a broken mod, change the last line of `mods\start.txt`: `stopped <id>` behind `runs`, or end the file with `loads <id>`.

## How the game meets the console

There are three doors, and Sony's libraries above them run as they are, with the game's own code.

1. **Kernel calls.** The library has one small function for each. At its PS2 address stands a way out to `kernel_calls.cpp`. A call that is
   not there yet stops the game with its name, because nobody knows what the game would do with a made-up answer; the game never makes one of them. A few functions are answered as a whole, because they use registers that only the
   PS2's processor has: caches, the reset of the vector units, a write to timer 2.
2. **Hardware registers.** They are not memory here, so an access raises an exception. The handler saves all registers and lets the
   function behind `on_hardware()` run like a call out of the game; `instruction.h` carries out a copy of the instruction with
   the value of the register. An exception costs 1.4 millionths of a second, a kernel call 0.04. So an instruction that has used a register 16 times is replaced
   by a call that leads to the same function (`replace()`); then an access costs about a tenth of it. There is room for the call in every instruction that has
   the address as a number, and in the test of a bit through a pointer with which Sony's library waits for the DMA. For such a test the pointer is looked at
   each time: if it does not lead to a register any more, the original instruction is put back (`restore()`).
3. **The second processor.** The library sends packets with `sceSifSetDma`. `sif.cpp` reads them, does what Sony's library does on the other side,
   and sends packets back, with an interrupt.

**Threads.** One thread of Windows runs all threads of the game, each on a stack of its own in 0x05000000. A thread runs until it waits, until
it makes a more important one ready, or until an interrupt does. Of equally important ones, the first in the queue runs; one that is
interrupted stays at the front, one that becomes ready goes to the end. A signal wakes the thread that has waited longest. What a
thread keeps for itself: the processor's registers, HI, LO, SA, the FPU's accumulator, Status. The registers of the vector unit are the same for
all, as on the console.

**Interrupts** come at kernel calls, at accesses to registers, and while all threads wait. Their handlers run on a stack of their own. None comes
between the two halves of 16 bytes for a FIFO: the compiler needs two instructions for them, the PS2 had one.

**Time** is counted in cycles of the console's processor (294,912,000 a second), never read from Windows. A kernel call takes 600 cycles, an
access to a register 64; the game's own calculations take none. While all threads wait, the time goes to the next event at once. When a
register is read again and again with the same result, each time takes twice as long as the one before, so that a wait for a whole picture
costs 16 accesses. So the game runs as fast as the PC can, and the same input gives the same run, to the cycle.

**Loops that wait for a variable** never leave the game, so a second thread looks every 2 ms whether anything has. If not, the game is
followed instruction by instruction, at first only for some hundred of them. If all registers and the stack come back to the same values without another write to memory in
between, the loop can never end by itself: then it is interrupted, always at the same instruction of it, and the time goes to the next event. A long
calculation is left alone. So it does not matter when the second thread looks. The way to the main menu has 2 such loops, which are interrupted
6 times; the log lists them.

**Nothing stands still without a word.** The game ends with a report if all threads wait for ten seconds (of the console) and nothing wakes one, if a
variable that a thread waits for does not change for so long, if the first thread, which draws the pictures, waits a minute for a signal, if an interrupt handler waits, and if a
handler calls a function of the kernel that changes threads. A register that does not change for ten seconds ends a test; Sony's library counts its rounds in such a wait and gives up at
some point, so a player's game may read on until then, and only ends if it still reads afterwards.

## How a program uses it

```cpp
ae3::claim_address_space();                        // before anything else can take the addresses
ae3::GameMap map = ae3::read_map(folder / "game.json");
ae3::load_image(folder / "game.elf", map);
ae3::load_program(program);                        // from the player's disc, for example SCUS_975.01: only its data is used
ae3::clear_code(map);
ae3::Jumps jumps(map);                             // the only one that writes at the PS2 addresses. jumps.watch() where calls are to be seen
jumps.write_all();
ae3::add_entry(missing_piece);                     // the first entry point: the image jumps there with the name of what is missing
ae3::watch_faults(map);

ae3::GameStack &stack = ae3::make_stack(0x20000);
ae3::Registers registers;                          // rdi, rsi ... and xmm0 to xmm7, as the Linux convention wants them
registers.integers[0] = 42;
ae3::call_game(map.find(0x00100000)->at, registers, stack); // the result is in registers.rax or xmm0
```

## Good to know

- **Addresses.** If Windows has put something into one of the ranges, the program starts itself once more: the new process is
  stopped before its first instruction, the ranges are reserved in it, then it runs. `start_reserved()` does the same for other processes.
  Under Wine and Proton (Linux) that is not always enough, because their own blocks are there before the first instruction. Then the same is tried once more with `ae3-port-wine.exe`, and what
  has to stay empty, like the addresses of the hardware registers, is reserved too. To try a test there, make the second file for it: `python tools/for_wine.py runtime_tests.exe runtime_tests-wine.exe`.
- **Memory.** The three views of main memory are one piece of memory. The pages with the jumps can be executed and read, through
  no view written. Everything else can never be executed.
- **Stacks.** Windows checks the limits of the current stack. `call.S` sets them at every crossing. Functions behind an entry point
  run on the stack of the Windows side, so they may call anything; they may also call the game again. That stack has 8 MB (a link option of
  the library). An exception that leaves such a function ends the call into the game with a report.
- **Threads.** `continue_with()` lets another call out of the game go on instead of the present one, and `prepare_call()` makes the first one for
  a new thread. A function that returns comes to the entry point `back + return_door`, where the stack is 8 bytes further than after a call.
- **Registers.** At the start of a call into the game and after a call out of it, registers without a meaning hold `leftover` (0). Nothing
  of the Windows side stays in them, so a mistake in game code behaves the same every time.
- **Float mode.** The game truncates and has no denormals (`MXCSR` 0xFFC0). Windows code keeps its own mode.
- **Null pointers.** An access below 0x10000 raises an exception. A test ends with it. In a player's game the instruction is then carried out once on 64 KB of zeros, which
  costs some microseconds each. The console has no memory there for a program, as far as is known, so it would stop: a line about a null pointer in the log is a sign that the port has left the
  way of the original somewhere before. The rest of what lies below the program (up to 0x100000) is handled in the same way; from 0x80000 on the console has memory there.
- **16 bytes at an address that is no multiple of 16.** The console ignores the lowest four bits of the address. A PC raises an exception, and in a player's game the instruction is
  then carried out at the address below. The image can be built so that this never happens (`quadwords` in `tools/gamebuild/passes.py`).
- **Reports.** The functions on the stack are found by their return addresses, because the image has no information for unwinding. A
  line can be left over from an earlier call. A function that ends with a jump to another one leaves no trace at all: then the report names
  the function that was called last.
- **Endless loops.** `interrupt_game()` ends a call into the game from another thread.
- **Full stacks** are noticed at the page below the stack. A function with a frame of more than 4 KB can jump over that page,
  unless the image is built with `-fstack-clash-protection`.
- The program must not be marked for hardware shadow stacks (`/CETCOMPAT`): a change of the stack is not possible with them.

## The graphics card

**It never gets far behind.** The program waits when the card has not finished the work of the last three fields, in the window, minimized and in a test without a window. Without this limit the work for a slow card piled up,
until Windows started its driver anew. A card that is lost is noticed at the end of the same field; then another device draws, and the next fields of the game fill it.

**How fine the picture is** follows from the window (`scale = auto`), as long as the card draws it in time. The card's own clock says how long it draws for each field, without the last step from the finished picture to the window,
because there it may have to wait for the screen. When the drawing thread has nothing left to do, and before it waits for the screen, the card gets all that is recorded. Its driver may keep the last commands back until more come, and then
a time without work would count as well: in the TV studio, where the game reads a picture back in every field, 5.5 ms instead of 1.6 on a Core Ultra 5. The times that follow are for 59.94 fields a second. The European game has 20 ms for a field
instead of 16.7, and there they are longer by as much. With more than 12 ms for three seconds the picture gets coarser,
and it never becomes as fine again in this start. The log has the mean at its end. A number behind `scale =` is not changed.

A card without a memory of its own begins with the resolution of the game. It gets a finer picture after 20 seconds in which it could have drawn that within 9 ms and no picture was late, and the
hardest of them says how fine. Only stages and cutscenes count: a film asks almost nothing of the card. The change takes as long as some fields (30 to 90 ms on an older laptop at half its speed), so
it waits until the game draws nothing, as it does while it loads.

Such a card shares the memory, and in a laptop the power, with the processor, and newer drivers of Intel hold a finished picture back for a while. Its own time knows nothing of that. So its picture
also gets coarser when pictures are late too often: after three seconds with four of them each, or after nine with two. Late means what the player sees, a picture that stays for two refreshes or is
left out, and not a field that has taken longer than usual. The reason can be another program, so it may try again after five minutes, then after ten, and so on. What nobody sees is not judged: a
minimized window, also not in the first fields after it, because the card answers later, or a picture that is about to get coarser.

## Trying the window

`tests/hidden_desktop.cpp` starts the program on a desktop of its own that no screen shows, prints every window it opens and the text of messages, and can change its size, fill the
screen, minimize and close it:

    hidden_desktop 60 resize fullscreen fullscreen minimize restore -- ae3-port.exe --settings test.ini

With `mute = yes` in that file, nobody notices it. `answers=ny` says no to the first question of the program, and yes to the second. A program that locks the bytes of the disc image for a while (`LockFileEx`) plays a drive that is away.

## Build and test

Needs clang 22 or newer with `ld.lld` (LLVM for Windows; Microsoft's standard library asks for this version), the Windows SDK, CMake and Ninja (both part of Visual Studio). In a
"Developer PowerShell for VS", with LLVM in the path ([BUILDING.md](../docs/BUILDING.md)), in the folder of the repository:

```powershell
cmake -S runtime -B build/runtime -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build/runtime
ctest --test-dir build/runtime --output-on-failure
```

The program is built with `services/`, `platform/`, `renderer/` and the picture chip that decodes the movies (`-DAE3_IPU=<its folder>`, `ipu/` by default).

The tests need no file of the game. `regional_tests <American image> <European image> <Japanese image>` tries the files from a second disc with the real ones, on a PC that has them, and `mods_disc_tests us=<American image> eu=<European image> jp=<Japanese image> real_discs` does the same for files of mods. Sixteen are those of [ps2autotests](https://github.com/unknownbrackets/ps2autotests) (`tests/ps2autotests/`): threads,
interrupt handlers, transfers with the scratchpad, tags with an interrupt, messages of the GS. They have to print exactly what a real PlayStation 2 has
printed. There are no recorded results for semaphores, priorities, rotation and alarms; the tests `order` and `no_signal` follow the documentation.

## Not certain, and not there yet

What a call returns that nothing has shown yet is the way it is described in the PS2SDK, and marked here:

- `RemoveIntcHandler` and `RemoveDmacHandler` return how many handlers are left. The kernel does not hold a semaphore at its largest number.
- A thread that changes its own priority goes to the end of the queue. So does one that is changed by another.
- `WaitSema` returns -1 when the semaphore is deleted or the wait is released.
- How long a list, a transfer or an answer of the second processor takes is a plain model, not measured: 4 cycles for 16 bytes, a tenth of a
  millisecond for an answer, a quarter of a second for a restart. Everything in a list has happened when it starts, only its interrupts and its end
  come later. So `GIF_STAT` and `VIF1_STAT` never show that something is under way, and of two messages of one list for the same register (SIGNAL, LABEL,
  FINISH) the processor sees the last.
- Where in a list a command stands that asks for an interrupt is not known here: they come at equal distances. VIF1 waits at such a command, but goes on
  behind MARK, as recorded on a console.
- The chip's version in `GS_CSR` is that of one model of the console. The library only stores it.
- The settings of the console are fixed for all three versions: English, 4:3, month first in a date, twelve hours, no time zone (`kernel_calls.cpp`).
- Stopped with their name: alarms of the kernel. Also in a test only, and without an effect in a player's game: channels that wait for each other, a channel that is changed while it
  runs, transfers that never end on the console, holding VIF1 or the transfers to the GS back, a picture mode other than that of the disc (NTSC for the American and the Japanese one, PAL for the European one), programs of the first vector unit from a list.
- A picture that is read back from the graphics card is not the same bit by bit on every card. The game only shows such pictures.
