# sound/

What the PlayStation 2's second processor (the IOP) does for the sound of Ape Escape 3, as C++. The game's music engine
("Sg2", source in the decompilation, `src/lib/sg2`) decides what is played. It runs on the main processor and is not part of this
folder. Below it, the game loads a driver of its own into the IOP, `sg2iopm1.irx`. It takes the engine's commands, keeps
streams (music, speech) going, and sets the registers of the sound chip through Sony's library `libsd`.

| File | What |
|---|---|
| `driver.h`, `driver.cpp` | The driver: 36 commands, two queues, the answer to the engine |
| `libsd.h`, `libsd.cpp` | The 13 functions of `libsd.irx` that the driver uses |
| `spu2.h`, `spu2.cpp` | The sound chip: registers, 2 MB of memory, 48 voices, reverb, sound input |
| `system.h`, `system.cpp` | All three with the time that transfers take. **This is what a program uses** |
| `machine.h` | What driver and library stand on; tests put something else there |
| `task.h` | The driver's two threads as coroutines |

There is no interpreter here and no data of the original, apart from the 32 values of its pitch table that do not follow the
formula. C++20, no dependencies.

This page and the comments often speak of *ps2xIOP*. That is the interpreter for this processor in [reape3](https://github.com/Open-Ape/reape3), which is built on
[PS2Recomp](https://github.com/ran-j/PS2Recomp). The original modules ran in it, so that this code could be compared with them.

## Use

```cpp
std::vector<std::uint8_t> iop_memory(2 * 1024 * 1024);
sound::System sound(iop_memory);       // the memory must live as long as `sound`

sound.run_to(cycle);                   // time only goes forward; 36,864,000 cycles are one second, 768 one sample
sound.call(function, data);            // the engine's RPC call to service 0x11223344
send_to_engine(sound.driver().answer());
play(sound.take_output());             // 48 kHz, 16 bits: left, right, left, right
```

- The engine calls once per tick, also when it has no commands. The call must not be left out: it is what refills the streams.
- The answer has 0x1C0 bytes, as many as the engine asks for. For a function other than 0 the original gives no answer.
- Copies of the main processor to IOP memory (`sceSifSetDma`) go directly into `iop_memory`. They must be there before the
  call that uses them.
- The start of the module needs nothing here. Its only argument is the priority of its thread (32 without one).
- `take_output()` must be called from time to time; the samples pile up.

What was not finished or cannot be done stops with an exception that names it, see "Limits".

## Commands

A command is four 32-bit words: number, a, b, c. "Voice" is 0 to 47: core x 24 + voice of the core. "Voices" are two words, one for
each core, bit n for voice n. The engine functions are named by their address (`func_00xxxxxx`); "game" means that the
function that sends it is called from outside the engine.

| No. | What | a | b | c | Sent by |
|---|---|---|---|---|---|
| 0 | nothing | | | | never |
| 1 | volume of a voice; negative turns the wave over | voice | left | right | 3FFC70 |
| 2 | envelope: the registers ADSR1 and ADSR2 | voice | ADSR1 | ADSR2 | 3FEC18 |
| 3 | where the sound begins | voice | address in sound memory, bytes | | 3FE480 |
| 4 | pitch, see below | voice | center, note, fine, bend (8 bits each, center on top) | bend range (top 8 bits), rate (low 16) | 3FFC70 |
| 5 | noise pitch (a = 0) or digital output (a = 1) | 0 or 1 | voice, or the mode | noise clock | 3F8690, 3F6118 (game) |
| 6 | main volume of a core | core | left | right | 3F68B8, 3F6948 (game) |
| 7 | key on | | voices 0 | voices 1 | 3FFC70 |
| 8 | key off | | voices 0 | voices 1 | 3FFC70 |
| 9 | the voices that go to the effect | | voices 0 | voices 1 | 3FFC70, 3F6890 (game) |
| 10 | the voices that make noise | | voices 0 | voices 1 | 3FFC70 |
| 11 | end of the effect's memory | core | address, bytes | | 3F6768 |
| 12 | effect type, at once. With bit 0x100 its memory is cleared, and the call waits for that | core | type 0 to 9 | | 3F6768 |
| 13 | the same with clearing, but in the transfer queue, so that the call does not wait | core | type 0 to 9 | | 3F6768 |
| 14 | effect volume, stored until the next 12 or 13 | core | left | right | 3F6768 |
| 15 | effect delay, stored; for types 7 and 8 | core | value | | 3F6768 |
| 16 | effect feedback, stored; for types 7 and 8 | core | value | | 3F6768 |
| 17 | start: 0 resets the chip and sets all volumes to 0, 1 leaves them | 0 or 1 | | | 3F6148, 3F6180 (game) |
| 18 | end: forgets the interrupt handler of channel 1 | | | | never |
| 19 | IOP memory to sound memory, through the transfer queue | IOP address | sound address | bytes | 3F6440, 3F6490 (game) |
| 20 | sound memory to IOP memory, the same way | IOP address | sound address | bytes | 3F6468 (game) |
| 21 | effect volume, at once | core | left | right | never |
| 22 | clears everything about streams | | | | 4028A0 |
| 23 | nothing | | | | 4028D0 |
| 24 | opens a stream on a voice, see below | packed | packed | packed | 402658 |
| 25 | forgets a stream; does not silence it | voice | | | 4026D8 |
| 26 | volume of streams | voices 0 | voices 1 | left in the upper, right in the lower half | 402708 |
| 27 | speed of streams | voices 0 | voices 1 | samples per second, 0 is a pause | 402780 |
| 28 | starts streams together | voices 0 | voices 1 | | 4027E8 |
| 29 | ends streams | voices 0 | voices 1 | | 402838 |
| 30 | sound input: gets ready | | | | never |
| 31, 33 | sound input: stops | | | | never |
| 32 | sound input: starts | IOP address | bytes | | never |
| 34 | sound input: volume | left | right | | never |
| 35 | sound input: 0 dry only, 1 also to the effect | 0 or 1 | | | never |

**Pitch.** `center` is the note at which the sound plays as it was recorded, at 44.1 kHz. A semitone has 16 steps, `fine` is signed
and counts them, `bend` is 0 to 127 with 64 in the middle, and `bend range` is in semitones. The table has 608 steps; the octave is
a shift. `rate` 0x1000 leaves the result as it is. Two entries of the table are wrong in the original (numbers 64 and 172) and
stay wrong here: a note that meets them is 54 or 128 cents flat.

**Opening a stream.** a: voice (bits 24-31), channels (16-23), bytes of its loop in sound memory (8-15, times 256), upper byte
of the loop's address. b: lower 16 bits of that address, upper 16 bits of the size of the buffer in IOP memory. c: lower byte of
that size, address of the buffer (24 bits).

**The answer.** 48 words with the envelope of each voice (ENVX); 48 words with each stream's position in its IOP buffer; the
position of the sound input; 1 while a transfer of command 19 or 20 is not done, reported as done once; two words 0. The
0x30 bytes behind that are the beginning of the driver's list of streams, because the engine asks for more than there is. The
engine does not read them.

## The life of a voice

Within one call the engine always sends in this order: noise clock, envelope and address of new voices; volume and pitch of all that
changed; effect and noise voices; key on; key off. A voice that is started and ended in the same tick gets both, the key off last.
After the key off the engine repeats it every tick until the voice's envelope in the answer is below 2. That is also how it learns
that a sound has ended by itself; there is no other sign. If the envelope never fell, the engine would run out of voices.

## The life of a stream

A stream is one voice per channel. Each plays a loop in sound memory that is refilled while it plays. The data lies in a
buffer in IOP memory, which the game refills on its side; in each 2,048 bytes of it the channels follow each other with
2,048 / channels bytes each.

1. **24** stores where everything is and sets the voice's envelope: full volume at once, a short dip to a sixteenth in the first
   30 ms (by the rules of the chip for these numbers), then full volume until the key-off.
2. **28** puts one refill of the first half for each voice into the stream queue, and one key-on for all of them behind it.
3. At the end of **every call** the driver first looks where each playing voice is (register NAX). If one has changed into
   the other half of its loop, a refill of the half that it left goes into the queue. Then **one** entry of the queue is done, and none
   while the last refill is still on its way to the chip. A stereo stream therefore starts three calls after its command.
4. A refill collects the voice's pieces from the IOP buffer and sets the flags of the first and last ADPCM block, so that the
   voice goes round: 6 and 2 in the first half, 2 and 3 in the second. Its position in the IOP buffer moves on by half a loop for each
   channel, but only in the call after the transfer has ended, and the engine reads it one call later.
5. **29** goes through the queue as well. It keys off and sets the position to 0. **25** forgets the rest.

If the calls stop, the loop repeats what it has.

## Timing

Nothing in the driver runs at a fixed interval. It acts when the engine calls (once per tick) and when a transfer ends.
So it does not matter that a European console shows 50 pictures a second and not 60; the test of the streams runs with both.

- Two threads: the one that serves calls, and below it (one priority step) one that works off transfers and waits for their end.
  In `System` a call happens at one moment. The original needs time for it: in ps2xIOP up to 53 samples (1.1 ms) in
  nine minutes of the game.
- A transfer takes half a cycle per byte in `System`, the same as in ps2xIOP. That number is an assumption there too.
- The sound input asks for 1,024 bytes every 256 samples (187.5 times a second).

## Memory

IOP: the driver's own buffers are inside the class (0x4000 bytes for one refill, 0x800 for the sound input). Everything else is where
the game puts it: sample data for command 19, stream buffers, input data.

Sound memory: the driver chooses nothing. The library uses

| Address | What |
|---|---|
| 0x5000 | one silent block of 16 bytes on which all voices are put at the start |
| end given by command 11, minus the size of the type | the effect's memory of a core. Sizes of types 0 to 9: 0x10, 0x26C0, 0x1F40, 0x4840, 0x6FE0, 0xADE0, 0xF6C0, 0x18040, 0x18040, 0x3C00. The end is always the last byte of 128 KB |

DMA channel 1 (core 1) carries samples, streams and zeros for the effects; channel 0 only the sound input.

## Quirks that are kept

Each has a line in `driver.cpp` that begins with "Quirk": the two wrong pitches; negative volumes one step too loud; a call with exactly
1,024 commands executes none of them; full queues overwrite their oldest entries; command 13 never recognises the type it already has;
closing a stream on core 1 drops the waiting jobs of a voice of core 0; `forget_stream_jobs` takes voices of core 1 out of the list of core 0; starting
the running sound input again skips a block; the dip at the beginning of each stream.

## Limits

These stop with an exception. The original reads or writes memory that is not its own there, or crashes: a command above 35; more than
1,024 commands in a call; a pitch outside the table; an effect on a core other than 0 and 1; a stream on a voice above 47 or with a loop
above 0x8000 bytes; a register that does not exist; an address outside the IOP's 2 MB.

Not in the chip model: the interrupt at an address (IRQA) and the areas where the chip records itself, which the driver does not use,
and the delay between key-on and the first sample, which every voice has on the console. See the head of `spu2.h` for the sources of its rules.

The sound input is written from public documentation. The engine never uses it, and ps2xIOP does not have it, so only
the driver's part of it is compared, not how it sounds.

## Tests

| | Needs | What |
|---|---|---|
| `tests/test_spu2.cpp`, `tests/test_driver.cpp` | nothing | Chip, driver and `System` with made-up data |
| `tests/chip_against_reference.cpp` | ps2xIOP | The same random accesses to both chips; every read and sample must be equal |
| `tests/compare.cpp` | ps2xIOP, a recording | The driver against the original module, see below |
| `tests/make_session.cpp` | ps2xIOP, the two modules from a disc | Makes recordings without the game |

`compare` plays a recording of the game on the interpreter with the original modules and notes each access to the chip. The
driver then gets the same input and must do the same: each register read and written, in the same order in each thread, with the same values;
the same bytes in each transfer; the same answers. Its writes go to our chip at the times of the original, and the samples must be
equal bit for bit. After that `System` plays the session on its own clock. There the order of writes is the same but the moments
differ by some samples, so its samples are not equal, and the program only prints how far they are apart.

Results:

| Recording | Without a difference |
|---|---|
| Nine minutes of the game: menu, a stage, a boss, the hub. 30,960 calls with 495,947 commands of 24 kinds, 3,073,801 accesses to the chip, 51,232,240 sample values | yes |
| Seventeen minutes of the game: many stages. 59,927 calls with 1,004,091 commands of the same 24 kinds, 6,048,743 accesses to the chip, 101,041,150 sample values | yes |
| `game` from `make_session`: like the engine, 24 kinds of commands | 40 of 40 |
| `limits`: full queues, calls that wait | 10 of 10 |
| `input`: the sound input | 40 of 40 |
| `random`: all 36 commands with sensible and strange numbers | 66 of 80 |

What differs in `random` is the moment at which one thread or an interrupt stops another in the middle of a few instructions, as far as
it was looked at. The running sound input makes this common there: in ps2xIOP it interrupts every 600 cycles, because it does not wait for the chip
to play the data. `session.cpp` lists the places where the order is taken from the original; the list is not complete. The
engine sends neither the input commands nor a type with the "clear" bit in command 12.

On its own clock `System` gives both sessions the same states and stream positions in every answer. 87,369 of 1,486,080 and 192,855 of
2,876,496 envelope values are those of a slightly different moment.

The recorder is a change to ps2xIOP that is not public yet, so the last three cannot be built from public sources at the moment:

```sh
tests/build.sh <ps2xIOP with the recorder> build
PS2X_IOP_RECORD=random.iop build/make_session <folder with the modules> random 1
build/compare random.iop
```
