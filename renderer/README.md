# Renderer: from the drawing list to the picture

The game describes a picture as a list for DMA channel 1. This library walks the list, runs its VIF1 commands, takes the
packets for the GS apart and hands a `Backend` few large draws with named states. There are two of them: `Software`, exact
and slow, and `Direct3D11` for the graphics card. There is no global state apart from constant tables. Everything but
`d3d11/` and `window/` needs only the standard library, zlib for PNG files and, for the vector programs, `game/vu` and `game/ee`.

| File | Task |
| --- | --- |
| `list.h` | DMA chain and VIF1: unpacks data for VU1, starts its programs through the `Vu1` interface |
| `worker.h` | a thread for the lists, so that the game goes on while its picture is drawn |
| `buffer.h` | bytes that are not cleared when they grow |
| `packets.h` | GIF tags, GS registers, vertices, pictures; joins primitives with the same state |
| `vector_programs.h` | a `Vu1` that runs the game's three programs for VU1 from `game/vu` |
| `state.h` | `State`, `Draw`, transfers, and the `Backend` interface |
| `memory.h` | the GS's 4 MB and its pixel layouts |
| `software.h` | a `Backend` that draws exactly like the console model that recorded the test pictures |
| `d3d11/d3d11.h` | a `Backend` for the graphics card (Windows only) |
| `texture_sum.h` | the sums by which a texture and a palette are known, here and in the names of files. They never change |
| `replacements.h` | [pictures of mods](#pictures-of-mods) in place of the game's textures, and every texture as a file for their makers |
| `picture_file.h` | PNG and DDS files that other people have made, smaller sizes of a picture, and PNG files for these makers |
| `png.h` | files in the format PNG |
| `display.h` | which part of the memory the television shows |
| `window/window.h` | the game's window: sizes, density of the screen, full screen, keys (Windows only) |
| `window/presenter.h` | device and swap chain of a window, and the clock of its screen |
| `window/look.h` | brightness, contrast, colour and the television look for the player's screen |
| `window/overlay.h` | plates and words over the finished picture, for the port's menu; the letters come from the program itself |
| `window/pacer.h` | when the next field of the television is due, on a screen of any rate: 59.94 a second, or 50 with the European version |

```cpp
Memory memory;
Software backend(memory);          // or the one for the graphics card
Packets packets(backend);
packets.restore(registers);        // only to start in the middle of the game
List list;                         // keeps VIF1's registers and VU1's data memory between lists
VectorPrograms vu1(program_memory, list.vu1_data(), packets); // program_memory: empty at the start of the game
list.run(kick, main_memory, scratchpad, vu1, packets);
```

A `Vu1` works on `list.vu1_data()` and calls `packets.feed(Path::program, ...)` whenever its program sends a packet.
`run` returns the commands that asked for an interrupt; raising it is the caller's task. All programs are finished when
their call returns, so the commands that wait for them do nothing. A list for DMA channel 2 has packets without commands:
`list.run_packets(kick, main_memory, scratchpad, packets)`.

## Build and test

The processor needs SSE4.1.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DAE3_PICTURES=<folder with recorded pictures>
    cmake --build build
    ctest --test-dir build --output-on-failure

- `synthetic` needs no data of the game. `jacket_test` neither: it tests the option for Kei's jacket (`game/vu/jacket.h`).
- `worker_test [seconds=4] [first game=1]` needs none either: a made-up game that changes its memory as soon as a list has started. It is meant
  to be built with `-fsanitize=thread` as well.
- `film_speed <film folder> [card=<name>|none] [scale=4] [fields=<n>] [skip=30] [slanted=0] [csv=<file>] [sums=<file>] [same=<file>] [textures=<folder>]
  [textures_out=<folder>] [pace=<n>]` (Windows) measures how long the lists of each field take, and how much of it the vector programs and the backend are. `sums`
  writes a sum of every shown picture into a file and `same` compares with one, so that two builds can be compared picture by picture. `textures` puts the
  [pictures of a mod](#pictures-of-mods) in the place of the film's textures, which another thread reads meanwhile. With `pace=60` that one has as much time as in the
  game. `textures_out` writes every texture into a file.
- `picture <field folder> [folder for PNG]` compares the GS's memory after each list, byte by byte, and the shown picture.
  For the first difference it names the page, the pixel and the last call that changed it. `picture_fast` does the same
  with the vector programs as the port runs them, and shows what that changes: nothing in the recorded pictures.
- `programs` needs no data of the game: it checks that code, start addresses and data that cannot be run stop with a
  message. `programs <field folder>...` measures lists without the drawing; `programs_recorded` is its other form.
- `synthetic_d3d11 [card]` (Windows) compares the graphics card with `Software` on random pictures: blending, tests,
  formats, palettes, wrapping, primitives, copies, targets as textures, text with many layers in one draw, thin triangles
  that cover each other, long random runs of targets, textures, palettes, uploads and copies that cover each other in part,
  what happens when more is made than is kept, and that nothing waits for the card where it need not. Without a name it uses WARP, which every PC has.
  `synthetic_d3d11 <card> lifetimes <first seed> <how many>` makes more of the long runs; a failure is cut to its last call.
- `replacements_tests [damaged files=20000]` needs no graphics card and no data of the game: names and sums, alpha, PNG and DDS files of every kind that it makes
  itself, whole and damaged ones, which picture counts, the limit of the memory, files that are written out, and both threads at once (also for a build with
  `-fsanitize=thread`).
- `replaced_d3d11 [card] [test, or all] [times]` (Windows) draws made-up textures with pictures of mods in their place, beside the same draws without them: the
  place, regions, the seam, alpha, palettes that change, distance, the game's own smaller pictures, slanted surfaces, a lost device, a card without room. Without a
  name it uses WARP. The debug layer has to be quiet, and no object may be left.
- `film_textures <film folder> <folder with pictures> [card=nvidia] [scale=1] [slanted=0] [fields=<n>] [out=<folder>] [keep=<folder>] [every=60] [most=<n>]`
  (Windows) plays a film with a folder of pictures beside the same film without them, and says how far the two are apart. `out` writes the textures of the film into
  a folder. Read into a program for pictures and saved again, they are a pack that must not change anything; `most=3` fails above that. `keep` writes both pictures
  beside each other, for a pack in which one sees the place: a grid, for example. `ctest` plays the made-up film (`make_film`) with a folder that has no pictures.
- `look_test [card]` (Windows) tests the picture settings on made-up pictures: what each of them changes, what none of them may change, the second set of
  targets, and what happens when the card has no room for it. Without a name it uses WARP. `look_speed [card]` measures the card's time for one slanted surface
  that fills a picture of 1536 by 1344, with each number of texels, and for the last pass to 1920 by 1440 with each look.
- `compare <field folder> <folder for PNG> [card] [nodebug]` measures how far the card is from `Software`, for whole lists
  and draw by draw, with a reason for each pixel, and writes both pictures, the difference times 16, and one at factor 4.
  It fails if `show()` at factor 1 does not give the bytes of the memory, or if a page differs that no list has drawn to.
- `film_check <film folder> [card] [every=30] [kept=<folder>] [scale=1] [pictures=<folder>] [fresh] [times=<n>] [debug]` (Windows) plays a film, the lists of many
  fields in a row, and tests what lives longer than one picture. `Software` must have the recorded sum of the GS's memory at
  every field; for the first wrong one it names the lists of that field. A card plays at the same time and is compared
  every so many fields: drawn pages by the size of the difference, all others to the last byte. It also reports the memory
  in use, what is kept, made and thrown away, and the slowest fields.
  - `every=0` compares only at the end. That is a test of its own, because comparing brings the card's pictures into the
    memory. `fresh` plays once more and forgets everything after each field: every shown picture and the end must be the
    same.
  - `times=10` plays the film ten times with one object: the end must stay the same, and the memory in use must not grow.
  - `scale` is the factor. `pictures` is a folder for PNG files of `Software` and the card at each comparison.
  - `kept` is a folder for the memories of `Software`, so that the next run does not draw them again.
- `make_film <film folder> <fields> synthetic` makes a film without data of the game; `ctest` plays one of 300 fields.
  `make_film <film folder> <fields> <hold> <change> <pictures/field>...` makes one from recorded pictures: `hold` fields of
  each in turn, with `change` textures altered before each list. The sums are those of `Software`, so such a film does
  not test `Software` itself. `film_reader` tests the reader. The format is described in `tests/film.h`.
- `viewer <picture or film folder> [card] [hidden]` (Windows) shows a recorded picture, or plays a film, in a window. Keys:
  1 to 8 factor, Space pause, right and left arrow one step, Alt+Enter full screen, Esc leave. The title says factor, card,
  and the milliseconds of processor and card. Without a card it takes the fastest. With `hidden` no window opens; it
  prints the fields a second for factors 1 to 4.
- `window_test [card] [shown] [part of a name]` (Windows) tests window, swap chain, keys, lost device and times with made-up
  pictures, on a desktop of its own that no screen shows. `shown` also opens the window there; with a third argument (the
  second can then be `hidden`) only the tests with it in their name run. The tests that really remove the device, one of them with pictures of mods on it,
  need a graphics card: they run Direct3D 11 on top of Direct3D 12, which alone can remove one on demand; WARP crashes then.
- `fuzz <seconds> [seed=1] [rounds=0] [on=count|software|card] [nocases] [case=<name>] [textures=<folder>] [folder]...` damages lists. Every one
  must end whole or with a `std::runtime_error`, and the same objects must run the next one. A folder is one list of a
  recorded picture (`<field>/kick0`) or a film; without one the lists are made up. It begins with single cases of mistakes that
  have been there. `seed=<that of a round> rounds=1`, with the same folders and `on=`, repeats a round. `textures` are pictures of a mod for the textures of
  recorded lists: whatever a damaged list does with a texture, the card has to draw it with them. It finds most in a build
  with `-DCMAKE_CXX_FLAGS="/EHsc /fsanitize=address" -DCMAKE_TRY_COMPILE_CONFIGURATION=Release`. It leaves out calls when a list asks for too many pixels.
- `speed <card> <field folder>...` measures processor and card time. `speed <card> groups <factor> <field folder>...` shows
  where the card's time goes, by the state of the calls. Cards: `nvidia`, `amd`, `intel`, `warp`, `any`.
- The debug layer needs the Windows feature "Graphics Tools". `synthetic_d3d11` says whether it had it.
- `statistics <field folder>...` counts what the lists ask for. Recorded pictures, films, `kept` folders and PNG files hold
  data of the game: they do not belong in a repository.

## The vector programs

A list uploads its programs for VU1 as code. `VectorPrograms` recognises them by a sum of that code and runs the C++ version
from `game/vu`; the code itself is not here. The model renderer consists of 26 parts with gaps between them, where code of
earlier programs remains, so the sum covers only the parts. All programs begin at address 0: only one is complete at a time.

These stop with a `std::runtime_error`: unknown code, a start address where no program begins, a command that `game/vu` does
not know, and a list that continues a program which has ended (MSCNT; no recorded list does). VU1's data memory is then half
done. `vu::stop` of `game/vu` would end the process, so `vector_programs.cpp` takes the place of `vu_common.cpp`.

| Library | Arithmetic | Used by |
| --- | --- | --- |
| `ae3_renderer_programs` | fast; `-DAE3_VECTOR_PROGRAMS_AS_RECORDED=ON` turns it into the other form | the port, `viewer`, `picture_fast`, `programs` |
| `ae3_renderer_programs_recorded` | like the console model that recorded the pictures | `picture`, `compare`, `speed`, `film_check` |

Tests with recorded lists link `ae3_renderer_recording`, or `ae3_renderer_recording_fast` for the port's form, never
both. The programs need the rounding "toward zero"; `VectorPrograms` sets it for each start and puts the caller's mode
back. They are compiled in a namespace of their own, so that a program can also contain the game's copy of `game/vu`.

The sources are expected in `../game`; `-DAE3_GAME=<folder>` names another place. They use the vector types of GCC and Clang.
For the Microsoft compiler the build makes a copy of `ee.h` whose type definitions come from `msvc/vector_types.h`; the
arithmetic is the same text. The build stops if those definitions are no longer the expected ones.

## What a backend gets

Calls come in the order of the list, and each one sees the result of those before it.

- `draw`: primitives of one kind and one state. Strips and fans are resolved to indices. Positions still contain
  `offset_x/y`. Unused parts of a state have default values, so states can be compared and used as keys.
- `upload`, `copy`, `download`: rectangles in the GS's memory. A list asks for bytes with `start_download`, which keeps the
  picture as it is at that moment; `Packets::take_download()` gives them. In some places the game does this for every
  picture. A card needs a while for it, so take the bytes as late as the game allows.
- `load_palette`: copies colours from the GS's memory to the palette memory. Loads that the next one replaces are left
  out where that is certain to change nothing.
- `flush_textures`: textures must show the current memory from here on.

Movies draw each of their 200,000 to 330,000 pixels as a point. `Packets` collects points whose state changes nothing about their colours and hands them
over as one `upload` to the place of the frame; if they do not fill a rectangle, as one `draw` without those that are drawn over.

A draw ends when the state, the kind or the path changes, and at every transfer, palette load or flush that is left.
`Draw::path` only matters for exact results: the console model rounds differently while a VU1 program runs.

## A thread of its own

On the console the game goes on while its picture is drawn. `Worker` (`worker.h`) is the thread for that: it does jobs one after
another, in the order in which they were posted. A field then takes as long as the slower of the two, not as long as both together.

```cpp
Pool<ListData> pool;       // lives longer than the worker
Worker worker;
LookAhead ahead;           // one for all lists of a List

// The game starts a list:
auto data = pool.take();
List::collect(kick, main_memory, scratchpad, *data, is_memory);  // copies what the list reads
const auto found = ahead.list(*data);                            // interrupts and MARKs, messages; data->bytes
worker.post([&, given = data.get()] { list.run(*pool.hold(given), vu1, packets); }, data->stream.size());
(void)data.release();                                            // the job gives it back
// The game may change its memory now.
```

**Which memory a list may refer to.** Any. Main memory, the scratchpad, a variable on a stack: `collect` follows the chain and copies
tags, commands and data on the game's thread, before the start of the list returns. `Allowed` is asked before each place is read, so
a chain that leads nowhere stops with a message and not with an access to memory that is not there.

**Why nobody can change it too early.** The jobs do not know the game's memory: `List::run(const ListData&, ...)` gets the copy and no
address. There is nothing to protect and nothing to wait for, also when the game writes over its list at once. The copy is
2.7 MB for a large list. `Pool` hands the same objects out again and again, so that only the first fields ask for memory.

**What the game sees of a list** is found by `LookAhead` in the same copy, before the job is posted: the commands with an
interrupt, `VIF1_MARK`, the registers SIGNAL, FINISH and LABEL, and the number of bytes. The interrupt comes when the model of the time
says, and nobody has to wait for the thread there. The same input gives the same run to the cycle, however fast the thread is.
A message that a vector program sends is the exception. No recorded list has one. The thread finds it, and `Graphics::reach`
hands it over at a fixed time, unless a later list has written the same register: the last value stays the last.

**What waits for what in the port:** there are three threads. The game's copies the list, the `Worker` runs lists, vector programs and packets, and its
backend (`DrawingThread` in `runtime/program`) only writes down what is to be drawn for a third one, which uses the graphics card.

| Who | waits for | why |
| --- | --- | --- |
| a list, a packet, a picture | everything posted before | one order on both threads |
| the game, at the start of each field | the lists of the field before | messages of vector programs come here, at a fixed time |
| the game, in each field | the last picture but one, down to the card | the player never sees older ones |
| the game, when it turns VIF1 round to read a picture back | everything | the picture has to be drawn |
| the game, when 4096 jobs or 256 MB wait | room | a game that never shows a field would fill the memory of the PC |
| the end of the program | everything | the backend must not go while a list draws |

**What the game's thread may not do:** use the `List`, the `Packets`, the vector programs, the backend, its `Memory` or the device's
immediate context while jobs wait or run. After `wait()` and until the next `post()` they are its own. `list.vif.mark` is the mark of
the list that is drawn now; the game reads `LookAhead::mark`. One thread posts and waits, and a job does neither.

**Exceptions.** `LookAhead` finds unknown commands and lists that end inside a command; such a list is not posted, so nothing of
it is drawn. Everything else comes up on the thread. The jobs behind the failed one do not run, and `wait` throws the
exception as soon as it is asked for that job or a later one. A wait for an earlier job does not throw: when an exception comes
must not depend on the speed of the thread. For the same reason `post` does not throw it, unless there is no room behind a failed job.
Then the job was not taken. After the exception the other jobs go on, and whoever catches it waits again. `LookAhead` does not
know where such a list has ended; to go on with exact marks and messages, give a new one the lengths and the mark of
`list.vif` while nothing runs.

**Float mode.** A job calculates with the rounding and the treatment of denormal numbers that the thread had which posted it, as if it
had called the job.

**The window.** Showing a picture is a job behind its lists, with a copy of the display registers from the start of the field; it goes on to the
thread that uses the card. `wait_for_refresh(false)`, `refresh` and the pacer stay on the game's thread, because they say when the next field may
begin and whether it gets a picture. The game's thread keeps a pointer to the presenter only for a moment: while there is one, no new swap chain can be made for the window.
A lost device is noticed and made new on the thread that uses the card; nothing is drawn while there is none.

**Where the runtime calls what:**

| Place | Calls |
| --- | --- |
| `Graphics::run_list`, `run_packets`, `write_list`, `write_packets` | `collect`, `LookAhead`, `post` |
| `Graphics::mark`, `take_messages` | nothing: what `LookAhead` has found |
| `Graphics::turn(true)` | waits, then `take_download` |
| `Graphics::run_first_unit` | runs at once: it draws nothing and has a `List` of its own |
| `Screen::field` | `reach` for the field before; then `post` with the picture |
| `Screen::on_drawing_thread` (profiles) | `wait` |
| `Screen::~Screen` | `settle`: waits for everything, and the first exception goes into the log |
| `Pictures` (the pictures of `Software`) | `use` without a thread, because it looks into `Memory`; `reach` in every field |

`Graphics::time()` is what lists cost the game's thread, `drawing_time()` what the `Worker` spends with them.

**For looking for a mistake:** `Worker::Options::at_once` runs every job inside `post`, with the same
order, copies and exceptions. If a mistake stays, it is not the thread's. `Graphics` then also waits after each list, so that an
exception comes out of the call that started it. It works this way until `use` asks for the thread, because without anybody who calls
`reach` in every field a failed list would stop all others and nobody would hear of it.

`worker_test` needs no data of the game and no graphics card. A made-up game builds lists in main memory, on the scratchpad and on a
stack, one in six damaged, and writes over all of it as soon as a list has started, with random delays in the thread and little
room. Memory, registers, pictures read back and exceptions have to be those of the same lists without a thread, and
interrupts, marks, messages and bytes those of `List::run` and `List::places`. `worker_test 60 1000` runs for a minute from game
1000 on. It is meant to be built with `-fsanitize=thread` as well.

## Lists that are damaged

`List::run` and `run_packets` throw a `std::runtime_error` on anything a list cannot contain, also on a chain of more than
64 MB or a million tags. What the list had begun is dropped then: open tags, primitives being joined, a picture that is not
complete, a palette load that was waiting. The registers of the GS and of VIF1 and VU1's memories stay as the list has left
them, so the next list can run with the same objects. The same happens when a backend throws. Whoever calls `Packets::feed`
without a `List` calls `Packets::drop()` after an exception.

- A palette load in a format that no palette has is left out. A frame or a shown picture of indices ends with a message.
- A draw has at most about 65,536 vertices; a longer one is split.
- In a draw that reads its own target, `Direct3D11` compares the first 8,192 triangles with each other; the rest is one run and
  may have wrong pixels where they cover each other.

## The graphics card

```cpp
Direct3D11 backend(device, memory, 3);    // feature level 11_0; three times the game's resolution
list.run(...);                            // as with every backend
backend.show(display, back_buffer_view, {x, y, width, height});
```

`Direct3D11` owns no window and no swap chain. The caller makes the device, has the back buffer, clears what lies beside the
picture and presents. All calls come from the thread of the immediate context. Between a `show` and the next list the
caller may use the context as it likes; the backend sets everything it needs again and leaves nothing bound. `show` takes
every size, so a new window size only needs new buffers for the swap chain. The game's picture is 4:3 on a television, or 16:9 if the player chooses that in the game's options.

- **Memory.** `Mirror` knows for every block of the 4 MB where its newest bytes are: in main memory, in an upload that
  is still in the order of its rows, or in a target. Uploads are put into the shuffled order of the GS only when
  something reads them in another way. The card's pictures come back only when a list reads them in a form the card has
  not, or asks for their bytes; the processor waits for these only if they are taken too early.
  `take_counts().read_backs` counts the waits, and `write_back()` brings everything back.
- **Waiting for the card** is the slowest thing that can happen, because the card first finishes all that it has been asked for: in a scene of
  this game ten waits for one picture took longer than all its drawing. What looks as if it needs one mostly does not:
  - A small upload into a picture of the card, such as a palette in a place where a picture was, brings nothing back. For each quarter of a
    block, and for its colours and its top bytes apart, `Mirror` knows whether the upload or the card has the newer ones.
  - A target that is used again gets only what is newer elsewhere: from the memory, or on the card from another target that has the same pages
    with another width. A page that one sprite replaces completely gets nothing, also if the sprite fails the alpha test and writes all the same: so
    some cutscenes copy their picture, once or twice in every field.
  - The picture behind the menus is made by 224 copies of one colour each, as 4-bit pixels, into the alpha of another picture. The card does them.
  - Of a texture it only matters what the draw reads. Beside that there may be another picture, which is not fetched before a draw reads it too.
  - The part of a palette that the game has not sent is fetched once, however often the palette is loaded, until the card draws there again.
  What remains is what the game itself asks for, small uploads that change only a part of such a quarter, and some rare forms.
- **Targets** are textures of their own, one for each place, width and format. A texture that lies in a target of the
  same width is read there, at the high resolution, also as indices in the alpha byte. A draw that reads its own frame
  gets a copy. A texture that has been sent whole over a target is read from the memory, even if the target still has the top bytes of its pixels,
  or what lies behind it: in the target its pixels would be large squares, and it would have no smaller pictures.
- **Textures** from an upload are kept by their content, because games send many of them one after another to the same
  place; all others by their place, until something writes there. The palette, and the alpha of 16-bit and 24-bit
  colours, are applied once and the result is kept by the content of both; the card filters such a finished texture by
  itself. A texture that gets new palettes all the time (unless it has smaller pictures: the shader does not know them),
  repeated regions that do not begin at 0, and indices in a target are looked up and filtered in the shader. Only the
  rows down to the last one that a draw reads are unpacked, in steps of 64.
- **Smaller pictures** (mipmaps) belong to such a finished texture if the state has them and all of them lie in the memory; for 32-bit colours,
  repeated regions and textures in a target there are none. They are the game's own, never made here. For each pixel the shader takes the level of the GS's formula,
  (log2(1/|Q|) << L) + K, at every factor: the smaller pictures of this game are not only reductions. Far away the colours are paler, the sky of
  `heaven_c` has clouds near the horizon that its largest picture does not have, and a screen shows its picture instead of its dots.
- **What is kept** has limits: textures 128 MB or 8192 of them, finished ones as much again, uploads in main memory 16
  MB, 1024 palettes. A new texture beyond that takes the place of the one that nobody has used for the longest time, and of the same shape also its
  texture on the card: a film brings a megabyte with every second field, and a driver that gives 64 MB back at once stands still for 40 ms. So at most 32
  go for one new texture. Where that is not enough, many small ones before a large one, there can be up to a quarter more for a moment. If no new one comes
  after that, up to four go with each field, of those that no field has used for a second.
  Uploads that newer ones have replaced go a few at a time for the same reason (all at once: 8 to 18 ms on a fast PC, every other minute), those first
  that the game has not sent for the longest time: about 90 pictures (1 MB) are sent anew in every field although others lay over them in between, and are
  still there. Up to 64 MB can come together if single blocks still wait for a part of them. From 24 targets on,
  those that nobody has used for 1000 uses go into the memory; at 64, or above 2 GB, the oldest go, down to 32 and 1 GB. `kept()` gives the numbers.
- **Palettes** from a target are copied aside, and the processor waits for them only if a draw uses the palette. Some are sent without an alpha
  and loaded with one, which only the card has: for that it waits only if the draw uses the alpha, and this game does not.
- **Blending** (`plan.h`): the card multiplies the target by a number from the shader, up to 1.0. For factors above that,
  for masks of single bits, for 16-bit frames and for large single sprites the shader reads a copy of the target and
  computes the GS's formula, which is exact. The card rounds to the nearest number and the GS down; the shader makes up
  for most of it, and a difference of 1 can remain. Solid parts are drawn without blending.
- **Primitives of one draw that cover each other** and read the target are split into runs. Each one goes into the first run
  after all those it covers (`Layers` finds these, and compares only triangles that are near each other), so things side by side share a run and the order stays where it matters. The copies for one
  draw end at the size of 64 pictures, or after 1024 runs; the rest is one run then, and may have wrong pixels.
- **Intel.** Some of its chips lose the order of small triangles that cover each other, in single pixels, when the shader gives
  the factor for the target in a second output. The few draws that need one are split into the same runs there, without copies: fewer pixels are wrong then.
- **Shaders.** A short pixel shader draws most of a scene: smooth, modulated, filtered, in perspective, in a 32-bit
  frame. The long one knows every state. Where the alpha shows that every pixel passes the alpha test, there is no test.
  A factor up to 1.0 that comes from the alpha goes to the card as the alpha itself, and a constant of the blending makes the alpha to write of it.
  Only shaders for the few other draws that blend with a number from the shader have a second output for it. A picture that is shown enlarged has a shader of its
  own, without the loops of the one for smaller windows, because it draws every pixel of the window.
- **Clearing.** A sprite of one colour over a whole target is a clear, unless the target holds something of use beside it.
- **Alpha test with "otherwise"** is drawn in two steps. **Depth** is a 32-bit float with 24 significant bits.
- **Position rules**: at every factor the corners stay where the game puts them. Sprites cover whole pixels of the game, so
  copies of pictures stay exact. Above factor 1 a single sprite that is not enlarged takes no colour from beside its part of
  the texture; a draw of several sprites still can, at its edges.
  When a picture of the card is copied with a shift, the filter would also mix in the column and the line beside it, which belong to other places of
  the memory. They are left out, because fetching them would send the picture through the main memory at the game's resolution. The same goes for the
  line that many regions of this game have too much, if only the card has it. But a column that a pixel of the game really shows is always fetched. With
  the filter that is one whose middle a pixel reaches here, because up to there it is only mixed into the texel before; without it, one that the console
  shows, which reads the texture at the corner of the pixel and not in its middle. At factor 1 the constructor's `exact` keeps all of that, for the tests;
  the port does not ask for it.
- **Lost device**: `DeviceLost` is thrown, at the latest by the next `show`. Drop the object and the device, make both new
  with the same `Memory`; pictures that only the card had are missing until the game draws them again.

Differences to `Software` that are on purpose or belong to cards:

| Reason | Size |
| --- | --- |
| The console model rounds towards zero in VU1 packets, so an alpha of 0x80 often becomes 0x7F there | 1 to 8, whole surfaces |
| The model gives pixels on an edge to every triangle that touches them, the card and the GS to one | single pixels, any size |
| Two surfaces in one plane: the last bits of the depth decide | single pixels, any size |
| A texel coordinate on a whole sixteenth, where the last bit of a float decides | up to 16 for each direction |
| Interpolation, filtering and blending of the card. Its filter has steps of 1/256, and modulating can double a difference | mostly 1, sometimes 2 |
| An alpha just at the limit of the alpha test, also of a surface below the last one | single pixels, any size |
| A depth beyond what the format holds: the model cuts the upper bits, the card keeps them (no film does it) | whole surfaces |

Time of the card for one picture in ms, on a laptop with Intel UHD Graphics and a GeForce RTX 3050 Ti (middle of 60; at
the lower factors the GeForce slows itself down, so its times jump there). The processor needs 1 to 3.4 ms with Intel
and 0.5 to 2.4 ms with the GeForce for the calls of the backend, and 2 to 8 ms for the list with the
vector programs (2.2, 7.3 and 4.9 for the largest lists of 3242, 7562 and 14338; `programs`).

| Picture | Intel 1 | 2 | 3 | 4 | 8 | GeForce 4 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 824, title | 1.4 | 3.5 | 7.3 | 11.8 | 47 | 1.7 | 6.2 |
| 1168, menu | 1.3 | 3.1 | 7.0 | 11.1 | 45 | 1.6 | 6.3 |
| 1547, hub | 2.2 | 5.8 | 12.6 | 21.0 | 87 | 3.9 | 10.1 |
| 3242, stage | 1.7 | 3.4 | 7.3 | 11.7 | 45 | 5.8 | 5.4 |
| 7562, fight | 1.9 | 4.9 | 10.9 | 18.0 | 72 | 2.7 | 7.6 |
| 14338, stage | 1.7 | 3.6 | 7.7 | 11.8 | 46 | 6.3 | 6.3 |

Both backends lack textures on points and lines, GS dithering, antialiasing and colours that wrap around.
Screens with a variable refresh rate get no special treatment. A draw that reads
other pixels of the frame it draws to sees the frame as it was before. A draw whose frame and depth share a page of the
memory, such as two 16-bit halves of it, keeps only one of them on the card, because pages have one owner. No film does it.

## Picture settings

`show` draws the player's picture. `capture` draws the game's own: photos, films, saved pictures and
tests take that one. `show_again` is `show` for a picture that stands still, below a menu: it counts as no other field of a woven film. In all three the caller draws
its own things over it last.

**See farther** defaults to **Original (PS2)**. **Full detail** uses the private picture for extra scenery. The game still decides which models are active and which
walls hide them. The port extends the last visible rigid mesh within the camera range so the level of detail stays consistent at the cutoff. A compatible
render pass supplies the camera and fog. The mesh supplies its transform, texture, palette and smaller pictures from the room
already in memory. A texture with a replacement file stays on the normal path. The private list has its own VIF, vector and
packet state. It cannot upload to the console or read back from it. The same snapshots accompany pictures between steps.
Downloads and captures omit that extra scenery. F1 starts or stops the observer when the player resumes.

The game draws distant monkeys itself, using the longer shrink and detail ranges. These monkeys can appear in
screenshots, F9 captures and game readbacks. The list keeps their packets for drawing but discounts extra transfers
for the clock, including calls made from those packets. See the runtime guide for timing limits.

**Brightness, contrast, colour and television** (`Look`) belong to the last pass, `look.hlsl`. It computes with fractions and rounds once at the end, with a little
noise that stands still and is the same for red, green and blue, so a sky gets no bands. With the usual values the old shaders run, and nothing of this.

- The first three are percentages from 0 to 200. Above 100 brightness lifts the dark parts, and white stays white. Contrast turns around the middle grey. Without
  colour the picture is black and white. The game's own page for the brightness only shows patches to set a television by.
- `soft`: a little more than one pixel of the console runs together sideways. It is an exact mean, so a thin line looks the same at every scale.
- `lines`: the gaps between the console's 448 or 512 lines are darker as well, by up to 14 %. Nothing gets lighter, because white would be cut off and the picture
  would get slow waves of light. That needs three rows of the screen for each line, a picture of 1344 or 1536 rows. A smaller one is only soft: there the lines would
  beat against the rows.
- `curved`: the edges bend a little inwards too, and the corners are darker. All of the picture stays visible.

**Slanted surfaces** (`set_slanted`, off without it). Far away on a slanted surface a pixel covers a row of texels, but it shows only one of them. Thin lines on the
ground break up there, and flicker when the camera moves. With 2, 4, 8 or 16 a pixel shows the mean of up to so many texels along the slope. They come from the same
smaller picture that the game's formula takes, for these are painted differently on purpose. A pixel that covers no more than one texel stays as it is. At 3 times the
console's resolution that is nearly all of them: in pictures from nearly every stage less than 2 % of the pixels changed in half of the pictures, and 18 % at most.

It is only for solid surfaces of the vector programs with a whole texture. What is cut out or shines through stays as it is (leaves, fences, hair, water, shadows,
glow), and so do draws that may only use a region of their texture, everything flat (letters, menus) and textures that the card has drawn. The alpha never changes,
because later draws go by it.

The game reads back what it has drawn, and draws with it. So its own pictures must not change, and everything is drawn twice: `Direct3D11` has a second `Work` with its
own copy of the memory and its own targets. It gets the same draws, uploads, copies and palettes, and only `show` takes the picture from there. The vector programs run
once. Apart from these means both sets have the same picture: with the means switched off for a test, not one pixel was different in three sessions through the whole
story, one for each version of the game and 990,000 fields together. When it is switched on in the middle of a game, the new set begins with the game's memory. What the
game does not draw again is coarse until then, as after a change of the scale. If the card has no room for the second set or refuses something in it, that set goes, the
game's own picture is left, and `slanted_problem` says why, once.

What that costs: the processor calls the backend twice, 1.5 instead of 0.8 ms for a field (a film at factor 3, with a GeForce RTX 4090). That card works twice as
long, 0.74 instead of 0.36 ms for a field and 13 instead of 8 ms for the longest one (a session of 57,000 fields at factor 3, the lowest time of each field in two or
three runs). WARP, which is the processor, needs 28 instead of 11 ms (the film at factor 2). The card needs twice the memory for its pictures, and making the second
set takes 5 ms, or 25 with WARP. Nobody has measured it on a weak card. But one that needs 7 to 13 ms at factor 3, like the Intel UHD above, has no time for twice as
much in a field of 16.7 ms, and then the automatic scale makes the whole picture coarser. There it is better left off.
The last pass to 1920 by 1440 takes 0.010 ms with the usual look, 0.016 with another brightness, contrast or colour, and 0.027 with a television; with WARP 1.7, 3.8
and 8 ms.

## Pictures of mods

A mod can have a picture for a texture of the game, up to 16 times as large in both directions. [FORMATS.md](../docs/mods/FORMATS.md#7-textures) says what somebody
has to know who makes one: the name of the file, PNG and DDS, the alpha. This chapter is about the way from there to the screen, and the other way round: every
texture as a file.

```cpp
const auto pictures = std::make_shared<Replacements>(Replacements::Options{.folders = {one, another}, .out = {}, .area = {}}); // folders of mods, those that count more first
Direct3D11 backend(device, memory, 3, false, pictures); // after a change of the scale or a lost device the next one gets the same pictures
backend.show(...);                                      // or not_shown(): once for each field, it is the clock of the pictures too
pictures->finish();                                     // at the end, when nothing draws any more
const auto report = pictures->report();                 // for the log: report[0] says what has become of those in the first folder
```

Without `Replacements` nothing of this runs: the same shaders, the same draws, and one pointer that is looked at. With them, a texture that has no picture goes the
usual way too.

**Which texture it is.** What the game sends to the graphics chip says it: the sum of the bytes, the size and the form (`TextureName`). The place in the memory says
nothing, because the game sends many textures to the same place, one after another. `Mirror::picture` finds what a texture was sent as, if nothing has been written
over it since, and `Textures` asks for the name once for each texture that it unpacks, not for each draw. A texture that the game sends in several pieces would have
no name, but this game hardly has any: in a recorded session of 30,500 fields that were 46 of 1.3 million draws, apart from those with pictures that the game has
drawn itself. There were 5,746 names. 4,892 of them are pictures of films, 327 are the sheet on which the game puts the letters of a sentence together, and 527 are
the textures that somebody can want to paint. They have 14 million texels, and at most 6 million of them were in use at one time.

**Texture sum 1 and palette sum 1** (`texture_sum.h`) stand in the names of other people's files, so they never change, also not for something better. All numbers
are whole ones of 64 bits without a sign, and what does not fit is cut off at the top. `^` is exclusive or, `>>` moves to the right. A *word* is eight bytes, the
lowest first.

```
texture sum 1 of the bytes d[0] ... d[n-1]:
    a = 9E3779B97F4A7C15, b = C2B2AE3D27D4EB4F
    step(x, y):  a = (a ^ x) * 87C37B91114253D5;  b = (b ^ y) * 4CF5AD432745937F;  a = a ^ (a >> 32);  b = b ^ (b >> 29);  a = a + b
    if n is 64 or more:
        s[0] ... s[7] = 1 ... 8
        for each whole group of 64 bytes, and k from 0 to 7:  s[k] = (s[k] ^ word k of the group) * 87C37B91114253D5;  s[k] = s[k] ^ (s[k] >> 32)
        step(s[0], s[1]);  step(s[2], s[3]);  step(s[4], s[5]);  step(s[6], s[7])
    for each whole group of 16 bytes of the rest:  step(its first word, its second word)
    for each byte that is still left:  step(the byte, its place in d)
    the sum is a and b, each with 16 digits, small letters

palette sum 1 of 16 colours (t4) or 256 colours (t8), each as a number of 32 bits with red in the lowest byte, then green, blue, alpha:
    s = 1469598103934665603 (decimal)
    for each colour c:  s = (s ^ c) * 1099511628211 (decimal);  s = s ^ (s >> 29)
```

| The bytes `(7 * i + 3) mod 256` for `i` from 0 to n - 1 | texture sum 1 |
| --- | --- |
| n = 0 | `9e3779b97f4a7c15c2b2ae3d27d4eb4f` |
| n = 1 | `c40ebc9fe74eeb976e97b31c0fb781ca` |
| n = 63 | `168b07eb221412280b811f54ce16946d` |
| n = 64 | `9fa23cfbe93b768a0482c2f3e12de76d` |
| n = 100 | `96d56645215334c26d837b428991e62b` |
| n = 8192 | `046667f036d411fd873694bfe5d22b49` |

| The colours | palette sum 1 |
| --- | --- |
| `80000000 + i * 111111` (hexadecimal) for `i` from 0 to 15 | `e3035cf6b25aa526` |
| `80000000 + i * 010101` (hexadecimal) for `i` from 0 to 255 | `38e15acda14fdf4a` |

**Where the picture lies.** It stands for what the game has sent at once, texel by texel, and the draw is not asked anything else. But a draw can use less of a
texture or more of it:

| The draw | What is shown |
| --- | --- |
| repeats the whole texture, or stops at its ends | the picture, wrapped and filtered by the card |
| uses only a region of it, or a corner because its size is given smaller | that part of the picture. The filter takes nothing from beside it |
| repeats such a region within itself | the shader finds the points one by one (`by_the_shader` in `replaced.hlsli`) |
| reads beyond what the game has sent, 64 lines where 56 were sent | the picture where it is, and the game's own texels beside it. At the seam the filter mixes the two, as it does with two texels |
| asks for no filter | the point of the picture that lies there, without a filter |

There is no second drawing without the mod: what the game reads back from the chip (`start_download`) has its pictures in it as well.

**Colours that change.** A picture stands for a texture with any palette, or with one palette alone. The first kind stays as it is where the game changes the
colours. With the second one a mod can have a picture for each, and for a palette without one the game's own texture is shown. In that session 6 of 517 textures with
a palette had more than one, and four of these had between 19 and 259: something that glows or goes from green to red. A texture that the game changes in parts has
no name any more until it is sent as a whole again, and the game's own is shown until then. Points and lines have no texture here at all.

**Alpha.** 255 in a file is the strongest alpha that the texture has at that moment, but at least 128, which is solid on the console. The points of a PNG file get
the console's numbers when it is read, for the palette of that moment. If a palette comes later whose strongest alpha is another one, the shader makes up for it, and
then an alpha can be one more or less than the game's. In a DDS file the numbers stay, and the shader does all of it. (BC1 knows only solid and clear, so it is
nothing for a shadow or a cloud.)

**Smaller sizes, for the distance.** A picture that is four times as large as the texture would flicker where the screen has fewer pixels than it has points. So a
PNG file gets smaller sizes when it is read, each of them half as large: every point is the mean of those that it covers, and what nearly shines through counts less
for its colour (behind the holes of a fence lie colours that nobody should see). A DDS file has what its maker has put into it, and the report says if that is
nothing. The shader takes the size that has one point for each pixel, with two limits, so that a mod changes how a texture is painted and not how the game looks far
away:

- It is never coarser than what the game shows there. Most textures of this game have no smaller pictures, so far away the picture ends at the size of the texture,
  and such a surface looks as restless as it always did, but not more.
- It is never finer than the game's by more than the picture is larger. Where the game takes the first of its own smaller pictures, a larger one begins with its
  second size.

**The game's own smaller pictures.** 91 of the 527 textures have some, and those are a fifth of all draws with textures. They are not only reductions: from one made
by the port they are 16 of 255 apart in the mean. Most are paler, the colour of the haze is mixed into them. A dozen are painted anew: stones lie at other places,
dots of a screen have stronger colours, a sky has streaks. A picture of a mod has nothing of that, and a wall would jump to other colours where it goes over to it.
So `Replaced::compare_smaller` looks once for each texture and palette what the game has done to its large picture, and the shader does the same with the one of the
mod:

- Each channel gets as pale, and moves as far to another colour, as in the game: the mean and the strength (standard deviation) become those of the game's smaller
  picture. A line through pairs of texels would fit better on paper, but where the stones lie elsewhere it makes one grey area of them.
- What else the game has painted there comes on top of it where the picture is like the game's: all of it up to 16 of 255 apart, nothing from 48 on. So a picture
  that is the same as the game's looks the same at every distance, and one that shows something else gets no stones of the game on it.

This takes 0.8 ms on the thread that draws, for a texture of 256x256, 2.3 at most. Where the shader finds the points by hand the game's smaller pictures are left
out, as with the game's own textures.

**Slanted surfaces** (`set_slanted`) have a second `Work`. Both have the same `Replacements`, so a file is read once and its picture lies on the card once. The
shader takes the mean of a row of points along the slope, as it does with the game's texels, and the size by the short side of what a pixel covers.

**Who waits for whom.** Nobody for a file. `Replacements` has one thread of its own, with a lower priority than the game's: it reads, unpacks, makes the smaller
sizes and hands the picture to the card. Direct3D allows that on any thread, and only the thread that draws uses the context. So the picture is there at once when it
is there, and until then the game's own texture is shown. Between the two threads there are single numbers and one lock, which the thread that draws only tries. What
it has got from `find()` stays until the next field but one ends, also if the other thread has just thrown it out. A driver that cannot make things for two threads
at once (`DriverConcurrentCreates`) lets them take turns, and then a draw that makes a texture itself could wait for a picture. No such driver has been measured.

**Room.** All pictures together get a quarter of the card's own memory, and never less than 256 MB: a card that shares the memory of the PC says little about it. A
pack with four times the size of every texture needs about 500 MB for the fullest scene as PNG, and a quarter of that as BC7 or BC3. If there is no room for another
one, those go that nobody has used for the longest time. What was in use within the last second stays, and the new one waits: a scene that needs more than there is
shows some of the game's own textures, and does not read the same files again and again. If the card has no room for something of the game itself, the pictures give
half of what they have (`give_way`), before the port takes a smaller scale.

**A lost card.** As long as the card is the same, its pictures stay, also with another scale. When the device is lost, `let_go()` has to come before the next one is
made. The thread that reads has hold of the lost one and of every picture on it, and while anybody has, Windows can refuse the window the swap chain of another
device. It did so for a device that a test had thrown away in the middle of a picture, and a game with pictures of mods would have ended there. The next backend has
the files read once more.

**Files of strangers.** `picture_file.h` believes nothing: a size, a sum, an offset or a count that does not fit is a sentence for the report, and so is a picture
that needs more memory than there is. No memory is asked for that the picture does not need. `replacements_tests` damages files at random; three million of them, in
a build with the checks of the compiler for memory and arithmetic, gave sentences or pictures and nothing else.

**The report** has every picture in one of its lines: it was used, or why not. Its texture did not come up, or was gone before the file had been read, another
picture for it counts more, nobody has painted on it, there was no room, or something is wrong with the file. The folders of the player are never in it, because logs
are shown to others.

**Every texture as a file** (`Options::out`, in the port `--textures-out`). The thread that draws hands over the upload and the palette, and the other one writes the
file. Each texture goes out once, with the colours that it has first and without a palette in its name. If it looks different later, a picture made from that file
would be wrong there. So the file gets its palette into its name then, and so do the files for the next eight looks. Somebody who makes all files larger with a
program gets a mod that has the right colours everywhere this way. `area` can name the stage, and then the file lies in a folder for it. A later start with the same
folder writes only what is new. What somebody has painted on stays as it is, also its name, and nothing is ever written over a file that is there. Three kinds do not
go out:

- Pictures of films: 32-bit colours that are there for no more than eight fields.
- The sheet for the letters. It is the only one with 512x512 indices of which all are 0 or 7. The game puts it together anew for each sentence, so nobody could use
  such a file.
- The game's own smaller pictures, because the port makes them from the large one.

A file says in itself (`tEXt`, with the name and the sum of its points) that it is still as the port has written it. If it comes back in a mod like that, nothing is
replaced by it, and a mod below it can have a picture for the same texture. In its own mod it still stands before the picture for every palette, so with its colours
the game's texture is shown. Programs for pictures leave these words out, or the points have changed: then it counts, even if it looks the same. And if the file for
every palette has lost its words, nothing more goes out for its texture: nobody can tell from which colours that picture was made, and a file with just these would
stand before it.

**What it costs.** Without mods nothing: in two films, at factor 1 to 4, with and without sharpened slanted surfaces, every picture has the sum that it had before
there were pictures of mods, and the lists of a field take the same time (3.6 ms in the mean before and after, film 1 at factor 4). For the worst case, film 1 got a
picture with eight times the size for every texture: 161 of them with up to 2048x2048 points, 876 MB on the card, all of them asked for in the first seconds, at 60
fields a second. A field took 3.74 ms in the mean instead of 3.66, none took 2.5 ms longer than without them, and the longest of all took 21 ms with them and 23
without: that is the first one, where the shaders come to the card (GeForce RTX 4090). Until a picture is there it takes 8 ms for a PNG file with four times the size
of its texture and 45 ms with eight times, in the mean over whole packs, and 2 ms for a DDS file with BC7 and four times the size (i9-14900K). So a scene that asks
for a hundred of them at once has all after 0.8 seconds, or after 0.2. How many files a mod has makes no difference for a field: with 20,000 more pictures, for
textures that the film does not have, it took as long. Their names take 0.1 seconds at the start and 25 MB of memory.

**How it is checked.** `replaced_d3d11` draws made-up textures with and without pictures, in all the ways of the table above. `film_textures` plays a film with a
pack beside the same film without it. With a pack of the game's own textures both show the same picture at the console's resolution. At higher factors some colours
are one apart, and none more than three: where a texture is larger than what the game has sent, the card rounds the place of a texel in another way for the two. That
was one colour in 5,000 with a GeForce RTX 4090 and one in 200 with WARP, the renderer of Windows without a card. In the recorded session with a pack of its own 570
pictures, none of 122 saved screens was more than three apart. Memory and sound were the same to the byte, also with a pack of four times the size. `fuzz` gives
lists at random to a card with a pack, for what no game does.

What cannot be replaced: a texture that the game sends in several pieces, one that it draws itself, and a picture of a film.

## The window

```cpp
Window window({L"Title"});
Presenter presenter(window, make_best_device());
Direct3D11 backend(presenter.device(), memory, 3);
Pacer pacer;                                             // or Pacer(1.0 / 50) for the European version
while (window.pump()) {
    const unsigned due = pacer.due(presenter.wait_for_refresh(), presenter.refresh());
    for (unsigned i = 0; i < due; ++i) { /* one field of the game: its lists run on `backend` */ }
    if (!due || window.minimized()) continue;
    const auto surface = presenter.begin();               // as large as the window is now, and black
    backend.show(display, surface.view, surface.picture); // 4:3 in the middle
    presenter.present();
    window.show();                                        // after the first picture, so that no empty window appears
}
```

- **Times.** The loop sleeps until the screen begins a refresh, and the pacer says how many fields to run. On 60 Hz one
  picture in about 1,000 stays for two refreshes, on 144 Hz pictures stay for two or three. The European version has 50 fields a second: on 60 Hz every
  fifth picture stays for two refreshes, and on 50 or 100 Hz all of them stay equally long. On a screen slower than the
  television some fields run without being shown. After a stop of more than a tenth of a second, or when the clock jumps
  back, nothing is caught up. From the start of a list to the screen it takes about two refreshes (13.8 ms at 144 Hz, measured
  with DXGI's frame statistics on a desktop that no screen shows).
- **A PC that is hardly fast enough.** If a refresh has begun while a field was at work, `wait_for_refresh` gives its time at once. It used to
  wait for the next one, so a field that was late by a moment cost a whole refresh. It knows the refreshes from its own waits, and from `begin`,
  when that has to wait until the screen has taken a picture. Before the first of them it knows nothing. Windows gives the rate as a whole number, and 60
  can mean 59.79, so a refresh may last 2 % longer than that says. If another thread draws, as in the port, ask
  `Pacer::shows` for each field. It leaves a picture out in two cases: if that one would have to wait for the one before, or if the next field will be done
  before the next refresh as well, as on a screen slower than the television. It takes the next field to be as long as the one before the present one, because a
  game often does most of its work in every second field. Leaving out every picture that
  was late gained nothing. On a 60 Hz screen one hiccup was enough, and a PC that needed more than half of a refresh for a field showed only every
  second one from then on, for seconds. Now the picture after a hiccup waits for the screen instead, and the next hiccup is not seen.
- **The queue becomes short again.** After such a hiccup the way from a list to the screen is one refresh longer. A PC that needs nearly all of its time is
  better off that way. On a faster one the player would only see later what a button does. So tell `Reserve` how long each picture has waited (`Presenter::waited`)
  and how long the card works for one. One that has not waited would have been late without the queue. After two seconds without such a one it leaves a picture
  out. One that has waited for hardly longer than the card works counts for a quarter there, and one that has waited for less takes two back.
  The tests "busy pc", "quick pc", "slower screen", "after a stop" and "European version" play all this with a made-up PC and screen: how many pictures the player sees, and how old they are.
- **While `begin` waits.** The queue takes one picture. As long as that one waits for the screen, `begin` waits as well, up to a whole refresh.
  Before that it hands the card all that has been drawn. Otherwise a driver may keep the last part of it until `present`, and then a weak card has
  nothing to do for up to 15 ms and has to hurry afterwards. The test "work before a wait" looks whether the card is done when the wait is over.
- **Minimized**: keep calling `wait_for_refresh` and run the fields that are due, without `begin` and `present`. It sleeps as
  usual, and hands the card its work, which would otherwise pile up in main memory. `set_full_screen` does nothing then.
- **Dragging the frame or an open menu**: Windows runs a loop of its own then and `pump` does not return.
  `Window::events.draw` is called instead, at each new size and about every 15 ms. Run the fields that are due there and
  draw, with `present(true)`.
- **Full screen** (Alt+Enter) is a window without a border, as large as the screen. The resolution of the desktop stays.
- **Lost device**: `show`, `write_back` and the calls of the presenter throw `DeviceLost`; the calls of a list never do.
  `wait_for_refresh` finds it also while minimized. In a pause, in which nothing is drawn, call `check_device` now and then.
  Drop the backend, then the presenter, and make both new for the same window and `Memory`, with `palettes()` as for
  another factor. While a driver is replaced there is no card for some seconds: use `make_best_device(true)`, which
  throws instead of taking WARP, and try again. If another card or WARP had to take over, `best_card()` says now and then
  whether the right one is back.
- **Something else that Direct3D refuses**, although the card is there: a call of a list throws it in a test. In a player's game
  (`common/oddities.h`) it is kept for `show`, like a loss. `NoRoom` is a lack of memory: begin again with a smaller factor.
- **A notice** (`Window::set_notice`) lies over the picture for a time in which no new one comes, and says why.
- **Films of two fields**: the game starts its program for films at another address for them, and the list says so to the
  backend (`Backend::woven_film`). For the next pictures `show` then takes only the lines of the field that is shown
  (`Display::second_field`), and between them the mean of the two beside. All other pictures are shown with all lines.
- **Place on the screen**: `decode_display` gives what the option "Screen position" has moved, in columns and lines. The European version puts its picture
  32 clock steps further to the right and 16 lines lower, where the middle of a European television is. So set `DisplayRegisters::pal` for it: otherwise its
  picture would look moved. It has 512 lines instead of 448, and its films have 512 or 640 columns.
- **Another factor**: `write_back()` and `palettes()`, then a new `Direct3D11` with the same `Memory`, and
  `set_palettes` with what the old one had. Without it, textures stay black until the game loads their palettes again.
- The order of going: backend, presenter, window. A window can have only one swap chain at a time.
- If the lists run on one thread and another one waits for the screen, that one calls `wait_for_refresh(false)`, which does not touch the
  context; `refresh` and `screens_changed` belong to it too.
- `tests/player.cpp` does all of this on one thread and is the example to follow.

## Where `Software` is not the console

`Software` repeats the console model that made the recordings. The real chip does some things differently. They stay as they
are, because the recordings would no longer fit; this is the list of what has to be settled later. One difference to the
model is on purpose: `Packets` keeps a 24-bit pixel that is cut by the end of a tag, as the GS does. Sources are quoted from
memory and not looked up again: "GS" is the GS User's Manual, "EE" the EE User's Manual (chapter on the GIF), "PCSX2" the
public behaviour of its software renderer. *Certain* means that several sources agree, *probable* that one does or that
details are open. "Used" was counted in the pictures 3242, 7562, 14338 and in two films of 900 and 700 fields; "no" means
not once.

### Used by the game

| Rule | `Software` | Console | Source | Certainty | Used |
| --- | --- | --- | --- | --- | --- |
| Sample point of a triangle | middle of the pixel, +0.5 (`draw_triangle`) | the whole coordinate itself, so half a pixel apart in shape, colour and texture | PCSX2 rasterizer | certain | every triangle |
| Edges of triangles | drawn by both neighbours, with a tolerance (`draw_triangle`, `outside`) | left and upper edge belong to it, right and lower do not | GS, drawing rules; PCSX2 | certain | every triangle; shows where blended ones meet |
| Sprite at a position between pixels | cut off to a whole pixel (`whole_position`) | begins and ends at the position rounded up | PCSX2 | certain | film 1: 34,750 of 40,330 sprites, film 2: 12,348 of 17,066 |
| Texture in a sprite | sampled at +0.5 pixel (`draw_sprite`) | sampled at the whole pixel, from the exact corner | PCSX2 | certain | every textured sprite |
| Sprite without width or height | at least one pixel (`draw_sprite`) | nothing | PCSX2 | probable | 9 in film 2 |
| Mipmaps: MXL, MMIN, LCM, L, K, MTBA | only the largest picture (`sample`); `Direct3D11` has them, see below | level for each pixel from Q, or a fixed one | GS, TEX1 and MIPTBP | certain | yes: 79,713 of 1.7 million textured states in film 1, 9,401 in film 2, also pictures 7562 and 14338 |
| Filter for larger and smaller | linear if either asks for it (`decode_state`) | chosen for each pixel by its level | GS, TEX1 | certain | 15 states in picture 7562 differ, none in the films |
| Weights of the filter | floats, result rounded to nearest (`mix`) | 4 bits of fraction, result cut off | PCSX2 | probable | every filtered texture, 1 or 2 steps |
| Rounding in packets of VU1 | towards zero (`Rounding`) | the GS does not know who sent a packet | GS | certain | most draws |
| Interpolation of colour, fog, depth | floats and doubles, depth +0.5 (`draw_triangle`) | fixed point with steps along edge and line | PCSX2 | probable | everywhere, last bits |
| Fog | both products are cut off on their own (`pixel`) | one sum may be cut off once: up to 1 brighter | GS, fogging | probable | 53,000 draws in film 1 |
| Texture buffer | one page, until TEXFLUSH (`texture_pixel`) | a buffer as well, but its exact rules are not public | GS, TEXFLUSH | probable | 87 and 39 draws use a page written since the last flush |
| Mix of the two display circuits | one picture (`decode_display`) | both, the second one line higher, mixed half and half | GS, PMODE and DISPLAY | certain | every field of both films |

### Not used by any counted list

| Rule | `Software` | Console | Source | Certainty |
| --- | --- | --- | --- | --- |
| Tag with NLOOP 0 | writes PRIM, sets Q to 1 (`Packets::open`) | everything but EOP is ignored | EE, GIFtag | certain. Such tags are frequent, but none has PRE, and the next tag sets Q again: no effect |
| PRE in REGLIST or IMAGE | writes PRIM (`open`) | only in PACKED | EE, GIFtag; PCSX2 | certain |
| Q = 0 | becomes 1 (`write_packed`, `write`) | a very large coordinate; PCSX2 takes the smallest float | PCSX2 | probable. Q = 0 arrives often, but never at a corner with S and T |
| Packed depth | rounded to 24 bits (`depth_of`) | all 32 bits | GS, XYZ2 | certain |
| Depth above the maximum of Z24, Z16 | compared whole, stored cut off (`pixel`) | limited to the maximum | PCSX2 | probable |
| Fraction of XYOFFSET | ignored (`position`, `whole_position`) | subtracted | GS, XYOFFSET | certain |
| Sprite with S T Q | each corner has its own Q | the second corner's Q for both | PCSX2 | probable |
| Points and lines with texture | without it (`draw_point`, `draw_line`) | with it | GS, primitives | certain |
| Last pixel of a line | drawn (`draw_line`) | not drawn | PCSX2 | probable |
| Nearest texel at negative coordinates | cut off towards zero (`sample`) | rounded down | PCSX2 | probable |
| AA1, dithering | not there | coverage as alpha; DIMX in 16-bit frames | GS, PRIM, DTHE | certain |
| COLCLAMP 0 | clamps all the same (`blend`) | the lowest 8 bits | GS, COLCLAMP | certain |
| PRIM.FIX, SCANMSK | ignored | fixed fragment values; leaves out odd or even lines | GS | certain |
| TEXA on Z24, Z16 textures | not applied (`expand_alpha`) | applied as for C24, C16 | PCSX2 | probable |
| ALPHA with the reserved value 3 | zero, or FIX (`decode_state`) | not defined | GS, ALPHA | certain |
| 256 entries with CSA other than 0 | from the offset to the end (`fill_palette`, `palette_entry`) | CSA has to be 0 | GS, TEX0 | probable |
| Transfers past 2048 | the coordinate goes on (`upload`, `copy`) | starts again at 0 | GS, TRXPOS; PCSX2 | probable |
| Local copy onto itself | pixel by pixel (`copy`) | in groups, so an overlap can differ | PCSX2 | probable. Film 2 has 189 copies, none onto itself |
| Unknown register | ends a test with a message, ignored in a player's game (`write`) | ignored | PCSX2 | probable |
| VIF: WL = 0 | counts as 1 (`List::unpack`) | counts as 256 | PCSX2 | probable |

### Looked at and the same as documented

PABE; FBA for each context, not in 24-bit frames; the alpha of a 24-bit or 16-bit target as factor (0x80, or 0x80 and 0);
the target alpha test, which every pixel of a 24-bit frame passes; "RGB only" of the alpha test, which is "colour only" in
24-bit and 16-bit frames; region clamp and region repeat; the four texture functions; texture sizes limited to 1024; CLD 0
to 5 with CBP0 and CBP1; 16-bit colours widened with zeros; HWREG; the direction bits of a copy. The game uses only 32-bit
frames, depth and palettes, always with CSA 0.
