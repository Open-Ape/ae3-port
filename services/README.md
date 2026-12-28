# services/

What the PlayStation 2's second processor (the IOP) does for Ape Escape 3 from power-on to playing: memory and modules, disc,
the game's own file reader, pads, memory cards, and the sound driver of `sound/`. On the console these are modules that the
game loads from its disc. Here they are C++ classes that answer the same calls in the same way. Nothing of the originals runs or is
contained here.

This page and the tests often speak of *ps2xIOP*. That is the interpreter for this processor in [reape3](https://github.com/Open-Ape/reape3), which is built on
[PS2Recomp](https://github.com/ran-j/PS2Recomp). The original modules ran in it, so that this code could be compared with them.

The other side, the main processor's kernel and its SIF functions, is in `runtime/`. Between the two stands
`runtime/second_processor.h`: `make_second_processor()` is in `processor.cpp`.

| File | What |
|---|---|
| `processor.h`, `.cpp` | Joins everything behind the contract; decides what the load of a module switches on |
| `service.h` | What a service is, and what it may do: `Board` (memory, clock, answers, copies, commands) |
| `board.h`, `.cpp` | The board itself |
| `timing.h` | How long the drive, the card and the pads take |
| `heap.h`, `modules.h` | Memory (0x80000003) and modules (0x80000006) |
| `drive.h`, `device_file.h` | The one disc drive that all share, and files that are loaded by their name through it |
| `disc.h`, `iso.h` | Disc (0x80000592 to 0x8000059C) and the directory of the image |
| `file3.h`, `file3_index.h`, `file3_streams.cpp`, `file3_task.h` | FILE3, the game's reader of `DATA.BIN`, and FILE, the older one of the Japanese disc |
| `pads.h`, `dualshock2.h` | Pads (0x80001300, 0x8000131C, 0x8000131E, 0x8000131F) |
| `cards.h`, `card_folder.h` | Memory cards (0x80000400) and their folder |
| `sound_service.h` | The sound driver (0x11223344); see `sound/README.md` |
| `system_files.h` | FILEIO (0x80000001): there from the start, because `sceFsInit` looks for it. It has open, read and close for `rom0:ROMVER`, the only file that the game opens by its name; everything else stops with its path or number. The version in it is that of a console from North America of 2001. Not the same as the command 0x80000001 of FILE3, which sets a software register |

## Rules for everybody who calls it

- Everything happens on the thread that calls. Nothing waits and nothing starts a thread. The same calls at the same cycles give
  the same events.
- An answer, a copy and a command are events, in the order in which the original makes them. Data for the main memory comes
  before the message that tells of it.
- Some events only come when time goes on. If `next_event()` is the present cycle, call `run_to()` with it.
- A command with data (`sceSifSendCmd` with a size): copy the data into `memory()` first, then call `command_with_data()` with their
  place and size.
- A service exists when its module has been loaded. A restart forgets modules, memory and everything that was on its way.
- What is not there stops a test with an exception that names the service and the function. In a player's game (`common/oddities.h`) the same
  sentence goes into the log, and the game gets its own packet back, as from the modules of Sony that do not know a function; a command that
  nobody listens to is dropped. "Stops" in the chapters below means this.

## Time

`timing.h` has a plain model of the drive (4x DVD: 2,704 sectors a second, a seek between 20 and 200 ms by distance, half a turn of
waiting), of the memory card and of the pads (once in a picture). The drive's data rate follows from the DVD standard. The seek
times, the card's times and the wait of half a turn are round numbers for a drive and card of that kind, not measured on a console.
`Timing::like_the_console = false` makes everything ready at the earliest moment that the order allows.

`Timing::picture` is the only length that depends on the disc: a 59.94th of a second for the American and the Japanese one, a 50th for the
European one. The program sets it from the television signal of the disc. The pads report once in it, and FILE3 looks once in it whether
the game is there. Everything else here is counted in seconds or waits for something, so no service assumes 60 pictures.

What time cannot change is the order within one service. What it does change: what the disc service answers while the drive is busy,
and how FILE3 cuts a long read into pieces, because it sends what is there when it looks.

## Memory: 0x80000003 (in FILEIO, on top of SYSMEM)

Offered from the start. Every answer is one word. It comes at once, except that of 3 for a file
that is there: it comes when the disc has been read. Blocks have a multiple of 256 bytes and start at one.

| No. | Name in the main processor's library | Sent | Answer |
|---|---|---|---|
| 1 | `sceSifAllocIopHeap` | size | address, 0 if there is no room. The lowest hole that is large enough |
| 2 | `sceSifFreeIopHeap`, `sceSifFreeSysMemory` | address | 0, or -1 if no block in use begins there |
| 3 | `sceSifLoadIopHeap` | address, path at +4 | 0 when the file is in memory, -1 if there is none. Only files of the disc |
| 4 | `sceSifAllocSysMemory` | size, place, address | the same. Place 0: lowest hole, 1: end of the highest hole, 2: exactly at the address, which must be a multiple of 256 |
| 5 | `sceSifQueryMemSize` | | 0x200000 |
| 6 | `sceSifQueryMaxFreeMemSize` | | size of the largest hole |
| 7 | `sceSifQueryTotalFreeMemSize` | | all that is free |
| 8 | `sceSifQueryBlockTopAddress` | address | where the block begins that the address lies in; top bit set if it is free; -1 if there is none |
| 9 | `sceSifQueryBlockSize` | address | its size, the same way |

The game asks at place 1 for a buffer into which it puts its modules one after the other, and frees it at the end. Stream and
sound buffers come from place 0. Which addresses it gets differs from the console, because the modules do not take room here.

## Modules: 0x80000006 (LOADFILE)

Offered from the start. The main processor copies a module into the second processor's memory with a transfer, then calls 6.

| No. | Sent | Answer |
|---|---|---|
| 0xFF | | 4 bytes, the text "3000": the version, which the library compares |
| 0 | +0 length of the arguments, +8 path (252 bytes), +260 arguments | as for 6; -203: no such file. The game has code for this way too, but loads its modules with 6 |
| 6 | +0 address, +4 length of the arguments (at most 252), +260 arguments, texts with a zero behind each | +0 number of the module or an error, +4 what its start function gave back. -201: no module there |
| 2 | +0 address, +4 size (0: 1 byte, 1: 2 bytes, 2: 4 bytes), +8 value | 0. Sets a value in memory |
| 3 | +0 address, +4 size | the value |

Who calls: 6 `_sceSifLoadModuleBuffer` (sends 512 bytes, wants 8), 0 `_sceSifLoadModule`, 0xFF `_lf_version` before a load,
2 `sceSifSetIopAddr`, 3 `sceSifGetIopAddr`. Not there, so they stop with their number: 1, 4 and 5 (programs for the main
processor), 7 to 10 (stop and look for modules).

A module is recognised by the FNV-1a sum of its whole file; its length comes from its ELF header. A module that is not in the
list of `modules.cpp` stops the program with the name that it carries inside. The start results in the list are those that
the originals give when ps2xIOP starts them.

## Drive (`drive.h`, `drive.cpp`)

There is one disc drive, and three users: the disc service (next chapter), FILE3, and the functions of the system that load a file by
its name. In the original all of them go through CDVDMAN, which refuses a command while another one is under way. `Drive` is that: the
head, "busy", the last error, the kind of disc that may be read, and those who wait. How long things take is in `timing.h`.

**While FILE3 reads**, the disc service answers:

| Call | Answer |
|---|---|
| drive ready (N 14), disc ready with a mode other than 0 | 6, not ready, at once |
| disc ready, mode 0 | waits until the drive is free, then 2 |
| error | 0: the read of FILE3 has cleared it |
| read into main memory, address even | fails at once: 0 bytes, no data, error 253. The end of FILE3's read sets the error to 0 again |
| read into main memory, uneven address | waits until the drive is free and then fails the same way. It does not read |
| read into second memory | tells every 8 ms how far FILE3's read is, answers when the drive is free, error 254. It does not read |
| seek, standby, stop, pause | nothing moves; the answer 0 comes when the drive is free |
| search | not found, at once, without an error, if it needs a sector that it does not know yet |
| time limit | 0 |

The main processor's library asks for "drive ready" before each of these commands and gives 0 back to the game without calling when it is
not, so the game normally sees that and no refused command.

**While the disc service works** (any of its commands), FILE3's reads are refused. FILE3 asks again every 10 ms (FILE: 16 ms), counted from the
first time, for as long as it takes. Here its thread sleeps until the drive is free and then looks at the time when the original would.

In both directions the one who is reading goes on first: a long read is not interrupted between its parts, and FILE3 can start its next
read before anybody who waits gets a turn. After that they look in the order in which they came.

**One error and one kind of disc for both.** Each command clears the error at its start and sets it at its end, whoever gave it. `sceCdMmode`
with a kind that is not in the drive stops FILE3 as well, until the right one is set.

Different from the original:

- FILE3 has CDVDMAN call it when its read is done. It asks for this call only once, before the first attempt, and CDVDMAN does not take
  the request while the drive is busy. So on the original, when FILE3 begins to wait during a command of the disc service, its read is done
  later, but nobody wakes FILE3, and it stands still for good. Here it goes on. A game that never does both at once sees no difference.
- A file that is loaded by its name waits until the drive is free. The original gives up after a second.
- `sceCdInit` while the drive works stops with a message.
- What a refused read leaves behind in CDVDMAN's own notes about the read under way is not modelled.

A restart of the second processor ends the command and forgets everybody who waits. The head stays where it is.

## Disc (`disc.h`, `disc.cpp`): 0x80000592, 593, 595, 597, 59A, 59C

Original: CDVDFSV, with CDVDMAN below it, both from IOPRP300.IMG. CDVDFSV registers these six numbers and no other.

The file is the same on the American and the European disc. The Japanese disc has an earlier one, in which only CDVDMAN, CDVDFSV and
SIFMAN are different. Both editions of the first two were compared with this code, and the only difference found is the version in the answer
to the start: the Japanese modules say 0x225. Here it is 0x226 for every disc, because `sceCdInit` only looks at the 2.

| Service | What | Thread of CDVDFSV |
|---|---|---|
| 0x80000592 | start | control |
| 0x80000593 | "S commands": clock, error, kind of disc | control |
| 0x8000059A | disc ready, the older number | control |
| 0x8000059C | disc ready | its own |
| 0x80000595 | "N commands": reads and everything else that moves the drive | drive |
| 0x80000597 | search a file | drive |

A thread does its calls one after the other. Calls of different threads overtake each other: the error and the clock are
answered in the middle of a read, a second N command or a search waits for the end of the first. (The main processor's library
does not let it come to that: `sceCdSync(1)` before each N command.)

Numbers are 32-bit words, little-endian. "Answer" is what the function writes. The buffers of CDVDFSV are never cleared: a caller
that asks for more gets what earlier answers left there, and so it is here.

### 0x80000592: start

The number of the function is not looked at.

| Data | Answer | Called by |
|---|---|---|
| +0 mode | +0: 1; +4: version of CDVDFSV, 0x226; +8: version of CDVDMAN, 0x226; +12: 0 (254 and 255 would switch on messages) | `sceCdInit` |

Mode 0 looks at the drive every 10 ms until it is ready, first after 10 ms. The other modes answer at once. All clear the error. Mode 5
is the end: afterwards the drive's interrupts are off, and here a read then stops with a message.

### 0x80000593: S commands

| No. | Name | Data | Answer | Called by | What it does |
|---|---|---|---|---|---|
| 0x01 | clock | - | +0: 1; +4: 0, second, minute, hour, 0, day, month, year; +12: rest | `sceCdReadClock` | BCD, Japanese time, year without the century |
| 0x03 | disc type | - | +0: 0x14 | nobody in the decompilation | a PlayStation 2 DVD |
| 0x04 | error | - | +0: error of the last command for the drive | `sceCdGetError` | see below; 0 during a read |
| 0x22 | media | +0: 1 CD, 2 DVD, 255 any | +0: 1 | `sceCdMmode` | reads of another kind are refused from now on. With more than 4 bytes of data, byte 4 must be 0; otherwise nothing happens and the last answer goes out again |
| 0x23 | priority | +0: priority | +0: 0, or -403 if not 9 to 123 | nobody | of CDVDFSV's threads; only the answer is modelled |
| 0x25 | time limit | +0: 1 or 2; +4: milliseconds | +0: 1, 0 for other kinds | nobody | for commands that hang; none does here |

Not there, stop with their number: 0x05 tray, 0x06 and 0x1A identification, 0x0B free command, 0x0C state, 0x15, 0x16 break, 0x21, 0x27 layers.

### 0x80000595: N commands

| No. | Name | Data | Answer | Called by |
|---|---|---|---|---|
| 1 | read into main memory | +0 first sector, +4 sectors, +8 address, +12 retries, +13 speed, +14 pattern (without meaning on a DVD), +16 address of the ends (144 bytes), +20 address of the progress (4 bytes) | +0: bytes read (the library asks for none) | `sceCdRead` |
| 5 | seek | +0 sector | +0: 1 | nobody |
| 6 | standby | - | +0: 1 | `sceCdStandby` |
| 7 | stop | - | +0: 1 | `sceCdStop` |
| 8 | pause | - | +0: 1 | nobody |
| 13 | read into second memory | as 1, the address is one of the second processor's | nothing | `sceCdReadIOPm` |
| 14 | drive ready | - | +0: 2 ready, 6 not, also for the wrong kind of disc | `sceCdNcmdDiskReady`, before nearly every N command |

Not there, stop with their number: 2 audio, 4 table of contents, 9 and 10 streams, 12 free command, 15 list of reads, 19.

**Read into main memory.** The main processor's cache has lines of 64 bytes. Whole lines are sent directly. What is left at both
ends (0 to 63 bytes) goes into a structure, and the read interrupt of the library (`_sceCd_cd_read_intr`) puts it in its place:

| +0 | +4 | +8 | +12 | +16 | +80 |
|---|---|---|---|---|---|
| bytes at the start | bytes at the end | address for the start | address for the end | 64 bytes for the start | 64 bytes for the end |

Order of the work:

1. If the address is not even: read 2 sectors (1 if the request ends there), keep the start.
2. The lines in between, in parts of at most 64 sectors; the first part goes up to the next sector number that is a multiple of 16. If the data
   does not begin at the start of a sector, one sector more is read. After each 16 sectors: the data. With an even address, one
   copy for each sector. Otherwise one copy, and the end of the last sector waits for the next block.
   Then the progress, except after the last block. After the part: the progress once more.
3. The end, as in 1.
4. The structure, the progress (now all bytes), the answer.

Quirk: the progress adds the size of the block that comes next, not of the one that was sent. So it does not count the first block
of a part and is right only at the very end.

**Read into second memory.** Every 16 sectors are written when they arrive. The original's thread looks every 8 ms whether the drive
is done: if not, it sends the progress (what had arrived before the latest block) and sleeps again. So the answer comes at a multiple of 8 ms
after the start. There is no last progress.

### 0x80000597: search

The number of the function is not looked at; the size of the data decides.

| Size | Data | Copy | Answer | Called by |
|---|---|---|---|---|
| 300 | +0 entry (36), +36 path (256), +292 address for the entry, +296 layer | entry, 36 bytes | +0: 1 found, 0 not | `sceCdLayerSearchFile`, `sceCdSearchFile` |
| 296 | the same without layer | 36 bytes | same | older libraries |
| other | +0 entry (32), +32 path (256), +288 address | 32 bytes | same | older libraries |

Entry: +0 first sector, +4 size, +8 name (16), +24 date (0, second, minute, hour, day, month, year in 2 bytes), +32 flags of the disc's
directory. The copy is always made; if nothing was found, the caller gets its own data back.

A path begins with `\` and is `\DIRECTORY\NAME;1`. Capital and small letters are different. Of the name only the first 12 letters count. Limits: at
most 6 directories below the root, 31 letters in each part of a path (more stops here with a message; the original writes over its stack), 128 directories, 64 files in a directory (with `.` and `..`), and only the first sector of the
table of directories (sector 257 on a DVD) and of each directory. The table is read once, a directory only if it is not the
latest one. Names of more than 15 letters run into the date, and shorter names leave what stood behind them before: the tables are kept
byte for byte like the original's.

### 0x8000059A, 0x8000059C: disc ready

| Data | Answer | Called by |
|---|---|---|
| +0 mode | +0: 2 ready, 6 not | `sceCdDiskReady`, `sceCdDiskReady_old` |

Mode 0 waits: it looks at once and then again 2 ms later, or when the drive is done. 8 asks for the drive's raw state and is not there.
All other modes answer at once.

### Errors (`sceCdGetError`)

| Number | When |
|---|---|
| 0 | all right; each command that starts clears it |
| 0x30 | a sector could not be read: at the uneven ends, into second memory, in a search, or if retries is 1 to 4 |
| 253 | the read into main memory failed: after 6 attempts, or the drive was busy or the kind of disc wrong (then an older error stays if the read begins with an uneven end) |
| 254 | the read into second memory was not started: wrong kind of disc, or the drive was busy. A search: wrong kind of disc |

After an error in the middle part, CDVDFSV reads 16 sectors nearby three times and then tries the whole part again, 6 attempts in all. With 1 to
4 retries there is one attempt, and the progress still goes through the remaining blocks. A failed end or middle leaves the sizes in
the structure as they were: the main processor then gets old bytes at the end. Only a failed start sets both to 0.

### Life

The service is there from the start of the processor. A restart forgets everything, also the tables of the search.

### Time

The program may select individual archive files with `Timing::quick_file`. FILE3 still waits for the drive, reads the same bytes and handles errors the same way. A selected block completes one cycle after the drive accepts it. Other files, memory cards and controller timing retain their usual rules.

All from `timing.h`. A read is `disc_read()` from the head's place for each block of 16 sectors. After it the head stands behind the last sector. The uneven
end reads a sector again that has already gone by, so it costs a seek in the plain model. There is no number for starting and stopping the motor;
the longest seek stands in for it.

### Limits and assumptions

- The first kind of disc is "any". CDVDMAN takes it from the boot information, which is not in the modules.
- What the drive does with a broken sector cannot be seen in the modules. Assumed: error 0x30, once for each attempt.
- One layer. The original asks the disc for its layers and changes the numbers of the second one by 16; the image is read by its own numbers.
  A search on layer 1 stops with a message.
- Sector numbers are given to `Outside::read_disc` as they come, also 0x100000 and above.
- Requests without sectors to an uneven address or into second memory, stop with a message.
- The data of a call is taken over when its turn comes, not when it arrives.

## FILE3: the game's reader of DATA.BIN (`file3.h`)

FILE3 opens files of the archive, reads them ahead into one common buffer and sends them to where the game wants them. It has no
service number. Requests lie in a ring in the second processor's memory, a command says that there are new ones, and answers are
commands too. It is one thread. `File3::run()` is that thread; `co_await` stands where the original sleeps.

Files: `file3.*` thread, registers, requests, answers; `file3_streams.cpp` buffer, drive, delivery; `file3_index.*` the archive's
directory; `file3_task.h` work that can sleep; `iso.*` the directory of the disc (not needed by FILE3: the game finds DATA.BIN itself).

### How the two sides find each other

Before the module is loaded, the game has put the archive's directory into the second processor's memory. After the load it sends
seven commands 0x80000001 (SIFCMD's own command). Behind the header of 16 bytes the packet has two words: number of a software
register and its value. Sender: `FileControl_default::initializeSifCmd` with `func_001DD130`.

| Register | Value | In the game |
|---|---|---|
| 25 | first sector of DATA.BIN on the disc | |
| 26 | address of the archive's directory in the second processor's memory | |
| 27 | number of the command for answers | 1 |
| 28 | number of the command that announces requests | 1 |
| 29 | bytes of the ring | 0x2000 |
| 30 | sectors of the buffer | 0x80 |
| 31 | 1: the others are there | 1 |

The thread looks at register 31 once in every picture. When it is not 0, it reads the others once, allocates
1080 + ring + 4096 x sectors bytes (its state, the ring, twice the buffer, of which only the second half is used) and sends two
commands 0x80000001: register 30 = address of the ring, then register 31 = 1. Without memory it sends register 30 = 0, register 31 = 1
and removes itself. The game waits for 31, then reads 30.

### Requests

The game writes requests one behind the other into the ring and sends the command from register 28 with an empty packet. The
requests travel with this command as its extra data, so they are there before it. Only the header says how many bytes came (bits 8 to
31 of its first word). The game sends at most up to the end of the ring and the rest with the next command (`func_001DD010`).

Every request begins with 16 bytes:

| Offset | |
|---|---|
| 0 | bytes of this request: where the next one begins. At or behind the end of the ring it goes on at its begin |
| 4 | number of the request |
| 8 | client: address of the game's own record (16 bytes, one of 16). FILE3 only gives it back; it must not be 0 |
| 12 | client's id. Also only given back |

| Number | Name | Data (offset) | Result | Sent by |
|---|---|---|---|---|
| 1 | version | | 0x105 (FILE: 0x103) | nobody in the decompilation |
| 3 | open | 16 mode for ioman, 20 rights for ioman (16 bits), 22 flags (16 bits), 24 begin or list of pieces, 28 end or 0, 32 path | handle 0 to 15, the lowest free one | `func_001DBD6C` |
| 4 | close | 16 handle | 0 | `func_001DBEC4` |
| 5 | cancel | client and id of the request to end | 0; no answer if there is none | `func_001DBF94` |
| 6 | seek | 16 handle, 20 offset, 24 from: 0 begin, 1 here | new place | `func_001DC044`, `func_001DCBA4` |
| 7 | read | 16 handle, 20 target, 24 bytes, 28 bit 0: target is in the second processor's memory | 0, then the pieces | `func_001DC134`, `func_001DCC30` |
| 8 | file number | 16 handle | offset of the file's entry in the directory | nobody in the decompilation. `func_001DC238` sends 8 with the data of a read: what it wants with it is not known |
| 9 | status | 16 target, only given back, 20 flags, 24 path | 0, and 64 bytes of status | `func_001DBB00` |
| 10 | list a directory | 16 target, 20 most entries, 24 bytes for names, 28 flags, 32 path | number of entries | `func_001DBC28` |
| 11 | load | 16 target, 20 offset in the file, 24 bytes, 28 flags (16 bits), 30 bit 0 as in read (16 bits), 32 path | 0, then the pieces | `func_001DC33C` |
| 12 | nothing | | 0 | nobody in the decompilation |
| 13 | pause | 16 handle, 20: 1 pause, 0 go on | 0 | `func_001DC498` |

Numbers 0, 2, 14 and above are skipped without an answer.

Flags: 4 the path is in the archive (else ioman opens it: not here, stops with the path). 1, 2 and 8 are the stream's own bits
(reading, close at the end, paused); the original takes them over if they are set in an open or a load.

### Answers

Command from register 27. Behind the header:

| Offset | |
|---|---|
| 0 | 32 |
| 4 | number of the request. The pieces of a load say 7 as well |
| 8, 12 | client and its id |
| 16 | result, or the bytes of this piece |
| 20 | address in the ring up to which requests are done: the game may write there again |
| 24 | 1: this request is finished |
| 28 | status: the target of the request, else 0 |
| 32 | only status: 64 bytes. +0 mode, +8 size, the rest 0 |

A read or load is answered at once with result 0, not finished. Then comes one answer for each piece: the data first, then the answer
with its size. The last one has 1 at offset 24. At the end of the file the last piece has 0 bytes. A piece that goes over the end of the
stream's part of the buffer is sent as two. The last (or only) copy is filled up to a multiple of 16 bytes with what follows in the
buffer: **up to 15 bytes behind the target are overwritten**. With a target in the second processor's memory there is no copy to
the main processor, only the answers.

List: one copy of 64 bytes for each entry (directories first, then files), each with an answer (result 0, not finished); then one copy
behind them with the addresses of the names (32 bits each) and the names; then an answer 0; then the answer with the number.
The original's names lie in a buffer of the size at offset 24, filled from the end; at least 260.

Results below zero: -1 cancel found nothing (not sent), -2 not in the archive, -9 no such handle, -12 list: too many entries or too
little room, -16 the stream already has a read (not sent), -24 already 16 files.

### Life

1. The thread takes requests until the ring is empty. A read of a stream that already waits for data stops this: the read and all
   behind it stay in the ring until the first one is finished.
2. It fills the buffer: for each stream in turn, as many sectors as are free in its part. It sleeps while the drive reads.
3. It gives each waiting stream what is there, up to what is wanted. A load closes its stream when it is finished.
4. From 1 again, while there is a request, somebody waits, or there is room to read ahead. Otherwise it sleeps.

The buffer is shared out anew with each open and close. The first stream gets all. Each new one gets half of the largest part. A
closed one gives its part to the stream in front of it, the first one to the next. What does not lie in the right half any more is
read again.

List of pieces (open with 0 at offset 28 and an address at 24): signed bytes in the second processor's memory. Above zero: read so many
sectors; below: skip so many; -128: end. FILE3 uses the list up: what has been read is taken off the numbers.

### Quirks that are kept

- **Seek does not check what is in the buffer.** It moves the read mark inside the stream's part. Forward over what has been read ahead
  is right. Backwards, or forward behind what was read ahead but still inside the part, the stream delivers what happens to lie
  there. A jump out of the part empties the buffer and is right.
- Seek at the end of a file starts reading again, finds nothing, and forgets that the last sector was not full: a read over the end
  then says too many bytes.
- A path in the root directory needs a slash in front. Without it the original never comes back; here it stops with the path.
- Status gives files the mode 0x1000 and directories 0x2000. The list has it the other way round. Status of something that is not
  there answers 0 with mode 0.
- Names of directories are compared only up to the end of the shorter one. For files the hash of the whole path protects against it;
  status and list of a directory can find one with a longer name.
- Seek with 24 = 2 does not mean "from the end": it only gives the place.
- An error in the middle of a list says "not finished" (0 at offset 24).
- The end of a part (offset 28) is only looked at in the first half of a read that goes around the buffer.
- A request of 0 bytes hangs the original; here it stops with a message.

### What stops with a message

Paths outside of the archive (open, load, status, list), software registers above 31, a request of 0 bytes, a read behind the end of a
file or of negative size (the original asks the drive for a negative number of sectors, or sends memory that is not the file's), a list
without memory, a broken directory.

### Time

A read takes `Timing::disc_read` from where the drive's head stands. If the drive is busy for somebody else, FILE3 waits (chapter "Drive"). Moving data between the processors takes no time.
While somebody waits for something that only a new request can bring (a paused stream), the original goes round without end; here
the thread sleeps until the next request. The answers are the same. When a read of the disc fails, the original tries again for ever; so
does this, with 10 ms in between.

### FILE, the module of the Japanese disc

The Japanese disc has `file.irx` (19,989 bytes) in place of `file3.irx` (21,333). It is an earlier state of the same program, and the Japanese
game packs its requests for it. `File3` is both: `Processor::module_started` gives it `Format::file` or `Format::file3` by the name in the
list of `modules.cpp`, so the module that the game loads decides, and not the disc. What is different:

| | FILE | FILE3 |
|---|---|---|
| Version (request 1) | 0x103 | 0x105 |
| Its own state in front of the ring | 888 bytes | 1080 |
| Open: rights | 32 bits at 20 | 16 bits at 20 |
| Open: flags | 32 bits at 24 | 16 bits at 22 |
| Open: path | at 28 | at 32 |
| Open: part of a file, list of pieces | not there, always the whole file | at 24 and 28 |
| Load: flags | 32 bits at 28, only the lowest 8 count | 16 bits at 28 |
| Load into the second processor's memory | not there, the target is always in the main memory | bit 0 at 30 |
| Asks a busy drive again | every 16 ms | every 10 ms |

Everything else is the same: the registers, the ring, all other requests, the answers and their order, the numbers for errors, how the buffer is
shared out, and the quirks above. A read (7) into the second processor's memory exists in both. Both drop the top bit of the size of a load.

A packet of one format makes no sense in the other: FILE3 looks for the path of FILE's "open" four bytes too late. The senders `func_001DBD6C` (open) and
`func_001DC33C` (load) are different in the Japanese version of the game for the same reason; `VERSION_SCPS_15096` in them shows both packets.

### Files of mods

Files of mods lie over the archive (`Outside::added_file` and what stands with it in `runtime/second_processor.h`). Requests with a path ask there
first, and then look into the directory of the disc. The number that they get for such a file begins at 0x40000, where the numbers of the disc never get,
because there they are places in a table that is counted with 16 bits in units of 4 bytes. So a stream knows from its number alone whom to ask for the
sector, the size and the name. The directory in the second processor's memory stays as it is on the disc. Without mods nobody has added a file, and each
request does the same as before, at the same cycle.

- Open, load, read, seek, pause and lists of pieces make no difference between the two kinds. A file of a mod lies on sectors behind the end of the disc, so
  the head goes there and back, and in the model of `timing.h` that is a long way.
- A path counts with all its letters. Several slashes in it are one, and slashes in front are none, as for the hash. Large and small letters differ:
  whoever adds files has to spell the folders of the disc as the disc does.
- Status knows a directory that only mods have. The list of a directory has what is on the disc, in its order and with the sizes of the disc, and then what
  mods have added. So a file that takes the place of one on the disc is in the list with the size of that one. The game does not notice: it takes only the
  names and the modes out of a list (`func_00250D84`, `func_00251CC0`). Status gives the size of the file of the mod, and a read ends there.
- A directory is found with the first letters of its name, see the quirks. If mods have one with just the name that is asked for, it is that one.
- The game asks for 64 names at most, with 1,024 bytes for them (`func_0024DD6C`), and does not look whether it gets an error instead of a list. The
  fullest folder that it lists has 22 names with 426 bytes. So what does not fit any more is left out, never refused, and a line in the log names it.
- The order of a list only says in which order the game loads the files. When it goes through a folder later, for example to run the scripts of a stage
  (`func_00203F9C`), it takes them by their names, byte by byte (`func_0025182C`).
- A file that turns out to be broken while the game runs is not there: `added_file` gives nothing for it, and the one of the disc counts, if there is one.

Nobody but FILE3 reads the archive's directory while the game runs, except for the main processor's own `CdvdFile`, which looks for the modules
(`.irx`) in it at the start. So a module cannot be replaced this way, and nobody needs that: the originals do not run here.

### The archive's directory

Header: "VFI" and 0; +16 number of files, +18 number of directories (16 bits each); +20 offset of the file table, +24 offset of the
directory table; +32 one pair for each file, sorted: hash of the path, place of the entry in the file table in units of 4 bytes.
The hash is a CRC-16 (polynomial 0x8408, low bit first, begin 0xFFFF) of the path without slashes in front; several slashes count as one.
Large and small letters differ. Entry of a directory: +0 its length, +2 its length with all below it, +4 the directory above, +6 its first
file in units of 4 bytes (0: none), +8 name. Entry of a file: +0 its length, +2 its directory, +4 first sector in DATA.BIN, +8 size,
+12 name.

## Pads: 0x80001300, 0x8000131C, 0x8000131E, 0x8000131F

Files: `pads.h`, `pads.cpp` (DBCMAN, SIO2D, DS1O, DS2O together), `dualshock2.h`, `dualshock2.cpp` (the controller itself).

### Who does what

- **DBCMAN** has the four services. All four numbers exist as soon as it is loaded; the other modules add none. It keeps a list
  of 16 sockets (made by the main processor) and a list of 16 devices (one for each loaded driver) and links what fits.
- **SIO2D** looks for new pads: port 0 when its count of pictures is a multiple of 60, port 1 thirty pictures later, and
  both ports at once when a driver is loaded, until one pad has been given away.
- **DS1O** and **DS2O** are drivers. One loaded driver serves one pad, so a program loads one for each pad. The first idle
  driver in the order of loading gets a new pad.
- **SIO2MAN** is only the serial line. It has no service.

`Pads::loaded()` gets the names of the modules: `sio2man`, `dbcman`, `sio2d`, then `ds1o` or `ds2o` once for each time it is
loaded. Others are ignored. A driver without `dbcman` and `sio2d` before it stops with a message.

**The game loads DS1O twice and never DS2O**: right behind DBCMAN it reads the same 5 sectors of the disc (0x100047) twice, and DS1O
has 9,509 bytes (5 sectors), DS2O 10,973 (6). So its pads are in the analog mode without pressures, id 0x73.

### Life

1. sceDbcInit waits for the four services, asks for the version (0x31x is needed) and gives the work address.
2. scePad2CreateSocket makes a socket for each port, with two reports of 128 bytes in main memory.
3. The driver talks with a new pad, one command per picture: open the settings, ask model, motors, combinations and modes,
   analog mode with the pad's button locked, assign the motors; DS2O also asks for and chooses all pressures and sets 12
   reference voltages; close the settings, first report. Until then the pad is not connected.
4. Then the device is linked with the first waiting socket that fits. The table of connections is copied, and in the same
   picture the first report. It has state 0, and its data are those of the pad before.
5. Once per picture the pad is asked. The answer is copied in the same picture. Motor values go out with the question.
6. A picture without an answer gives a report with state 3 and the old data. At the tenth in a row the driver gives up without a
   report, and one picture later the table is copied with a 0. The same happens at once if the id changes, for example
   when a pad was unplugged for a moment and comes back in digital mode. SIO2D then finds it again within 60 pictures.

### Service 0x80001300

The packet has 144 bytes in both directions and one buffer. The answer is the buffer: what the function does not write comes
back as it was sent, and what was not sent comes back as it was after the call before.

| Function | Name | Sent | Answer | Called by | What it does |
|---|---|---|---|---|---|
| 0x80001301 | create socket | 0 options (1 same kind, 2 same port and slot, 4 same number, 8 same name), 4 kind (1: pad), 8 port, 12 slot, 16 number, 20 name (16 bytes), 40 and 44 addresses of the two reports | 36: socket 0..15 or -21 | sceDbcCreateSocket (scePad2CreateSocket sets 1 and gives the port's 2) | takes the first free socket, links it with the first waiting device that fits; if so, copies the table before the answer |
| 0x80001302 | delete socket | 0 socket | 4: 1 or -22 | sceDbcDeleteSocket | the device waits again; copies the table before the answer |
| 0x80001303 | device number | 0 socket | 4: device or -12 | sceDbcGetDepNumber (scePad2LinkDriver) | |
| 0x80001304 | set work address | 4 address | 0: 1 | sceDbcSetWorkAddr | copies the table at once; with address 0 there are no copies any more |
| 0x80001315 | init socket | 0 socket | 4: 1, -22, -23 | sceDbcInitSocket | the pad drivers do nothing |
| 0x80001316 | reset socket | 0 socket | 4: 1, -22, -23 | sceDbcResetSocket | the pad drivers do nothing |
| 0x80001317 | device status | | 4: 0 | sceDbcGetDeviceStatus | "not supported" in the original too |
| 0x80001318 | send and receive | 0 socket, 4 channel, 8 size, 12 size of the answer, 16 data | 12 size, 144 data, 272 result | sceDbcSRData | result and data lie behind the 144 bytes that libdbc asks for, in the buffer of the next service. The caller never sees them |
| 0x80001319 | send | 0 socket, 4 channel, 8 size, 12 data | 140 result | sceDbcSendData | |
| 0x8000131A | receive | 0 socket, 4 channel | 8 size, 12 data, 140 result | sceDbcReceiveData (scePad2GetState, sceVibGetProfile) | |
| 0x8000131D | socket of a port | 16 port, 20 slot | 4: socket, -12 or -22; 8: 2 | func_004076E0 | |
| 0x80001363 | version | | 0: 0x310 | sceDbcGetModVersion | |

Every other function stops with service and number. The original gives the packet back unchanged. That includes 0x80001305
(sceDbcGetIopDmabuff), which this DBCMAN does not have.

### Services 0x8000131C, 0x8000131E, 0x8000131F

They send to a device, like function 0x80001319, without looking at the function's number. Socket, channel, size and data lie at 0, 4, 8 and 12.

| Service | Packet | Result at | Called by |
|---|---|---|---|
| 0x8000131C | 8,336 bytes | 8332 | sceDbcSendData3 |
| 0x8000131E, 0x8000131F | 144 bytes | 140 | sceDbcSendData2, in turn (sceVibSetActParam) |

### Channels

A channel is a word: bits 24..31 count (always 1), 16..23 group, 0..13 function.

| Channel | Direction | Data |
|---|---|---|
| 0x01010002 | receive | 4 bytes: the pad's id when it was connected (0x41, 0x73, 0x79) |
| 0x0101000C | receive | 1 byte: state (0 starting, 1 stable, 3 no answer) |
| 0x01020002 | receive | 4 bytes: which values a report has, a bit for each |
| 0x01030002 | receive | 1 byte: which motors there are (3: both) |
| 0x0103000B | send | 0 size of the profile, 4 size of the values, 8 values, then the profile |

Motor values: profile 1: bit 0 is the small motor. 2: a byte for the large motor. 3: 9 bits, first the small motor, then 8 bits of the large one.

### The report in main memory (128 bytes, once per picture)

| Offset | What |
|---|---|
| 0 | state |
| 1 | size of data and profile |
| 2 | size of the data: 2 digital, 6 analog, 18 with pressures |
| 3 | size of the profile: 4 |
| 4 | 1: the pad answered |
| 28 | the data, then the profile; the rest of the 32 bytes is 0 |
| 124 | count of pictures since the pad was found by its driver, from 0 |

A report with an even count goes to the first address, one with an odd count to the second. The library takes the one with the
higher count. The data are as the pad sends them: buttons (a pressed one is 0), right x and y, left x and y, 12 pressures. A digital
pad's buttons close up over the missing L3 and R3. DS2O makes the pressures fit the buttons: a pressed button has at least 1, another one 0.

### The table of connections

128 bytes to the work address whenever a link is made or ends. Bytes 0..63: a word for each socket, 1 if linked. The library
reads no more. Bytes 72..127 are the start of the original's list of devices (its table is only 64 bytes long): state, kind,
number, address of its functions, port, slot, name. The addresses (84 and 124) and the unused rest of the name (97..111)
are 0 here.

### Error numbers

| Number | Meaning |
|---|---|
| -1 | the device does not take it: count is not 1, no motors, unknown motor profile |
| -2 | no such group |
| -3 | no such function in the group |
| -12 | no device |
| -21 | no free socket |
| -22 | no such socket |
| -23 | no device is linked with the socket |

### Quirks and limits

- Drivers that give up their pad come before all others in a picture, then the drivers in the order of loading.
- A driver's packet is not cleared for a new pad.
- DS1O with a pad that sends pressures copies nothing and answers -1 for its profiles. This happens only if DS2O had the pad before.
- These stop with a message, because the original reads or writes memory that is not its own: a question sent as an order
  (it writes to address 0), an order sent as a question (it reads from address 0), a motor profile outside of the packet, a
  packet longer than its buffer, deleting a socket below -11 or above 15.
- A service begins with controllers as after power-on. After a restart of the console's second processor a real pad keeps its
  settings; the original then needs one picture more to find it.
- Within a picture everything happens at its begin (the looking for pads a twelfth of a picture later), and a question takes no time.
- Pads and memory cards hang on the same serial bus. While a card is read, the original gets to the pads less often: in ps2xIOP
  about 6 pictures in 7 have a report then. Here every picture has one.

## Memory cards: 0x80000400 (`cards.*`, `card_folder.*`)

Sony's MCSERV is a small front: it unpacks a call, asks MCMAN, which knows the file system of the card, and copies the results into the main memory. `Cards` is both. The library on the main processor (`decomp/src/lib/sdk/991111/sceMc*.c`, `memory_card_*.c`) sends two kinds of packets:

- by handle, 48 bytes: 0 handle, 4 port, 8 slot, 12 size, 16 offset, 20 origin, 24 buffer, 28 second address, 32 up to 16 bytes of data
- by name, 1044 bytes: 0 port, 4 slot, 8 flags, 12 how many, 16 table, 20 name

The answer is always the same buffer of three words: result, version of MCSERV (0x210), version of MCMAN (0x230). The versions are 0 until the first call of 0xFE. The library asks for one word, only 0xFE for three.

| No. | Library function | Uses | Copies before the answer | Result |
|---|---|---|---|---|
| 0x01 | sceMcGetInfo | port, slot at 4 and 8; wants format (12), free (16), type (20); block at 28 | 192 bytes: 0 type (2), 4 free clusters, 144 formatted | 0, -1, -2, -11 |
| 0x02 | sceMcOpen, sceMcMkdir (flag 0x40) | flags at 8, name | | handle 0 to 2; 0 for a new directory |
| 0x03 | sceMcClose | handle | | 0 |
| 0x04 | sceMcSeek | handle, offset at 16, origin at 20 (0 begin, 2 end, all others: where it stands) | | new position, never below 0 |
| 0x05 | sceMcRead | handle, size at 12, to 24, ends to 28 | whole lines of 64 bytes, at most 8192 a time; then 192 bytes with the ends | bytes read |
| 0x06 | sceMcWrite | handle, bytes in the packet at 20 (their number), size of the rest at 12, rest from 24 | (reads the main memory, 8192 bytes a time) | bytes written |
| 0x0A | sceMcFlush | handle | | 0 |
| 0x0C | sceMcChdir | name, table | 1024 bytes with the path, also after an error | 0 |
| 0x0D | sceMcGetDir | flags (0 begin, other: go on), how many (12), table (16), name with `?` and `*` | 64 bytes for each entry | how many; with a negative "how many" it only counts |
| 0x0E | sceMcSetFileInfo, sceMcRename (flag 0x10) | flags, 64 bytes from 16, name | (reads the main memory) | 0 |
| 0x0F | sceMcDelete | name; flags are always 0 | | 0 |
| 0x10 | sceMcFormat | port and slot at 4 and 8 | | 0 |
| 0x11 | sceMcUnformat | port and slot at 4 and 8 | | 0 |
| 0x12 | sceMcGetEntSpace | name of a directory | | free entries without a new cluster |
| 0x14 | sceMcChangeThreadPriority | priority at 20, 9 to 123 | | 0, -403 |
| 0x15 | sceMcGetSlotMax | port at 0 | | 1 (no multitap) |
| 0xFE | sceMcInit | | | 0 and the versions |

In the game `func_00256640` uses information, format, open, read, write, close, make directory, delete and list.

Not there: 0x33, which the library never sends, and 53 (sceMcUdCheckNewCard), which this MCSERV does not know: it would answer with the result of the call before. Both stop with their number. Delete with flags (bring a deleted file back) stops with a message too, and so do negative sizes, ports other than 0 and 1, and slots above 3.

Block with the ends of a read: 0 bytes at the begin, 4 bytes at the end, 8 and 12 where they belong, 16 and 80 the bytes. The original copies its stack: what it does not fill is random there and 0 here.

Entry of a list: 0 created, 8 modified (0, second, minute, hour, day, month, year in two bytes), 16 size (0 for a directory), 20 mode, 24 attributes of the program, 32 name.

### Errors

-1 a formatted card that is new, -2 not formatted, -3 full, -4 not found, name not allowed or handle not open, -5 not allowed, -6 not empty, or a file where a directory should be, -7 more than three open files, -11 no card (information), -12 no card, or one that nobody has looked at (everything else), -43 opening could not remove the old file, -403 priority.

### Life

- A new card is found only by the information (0x01). It says -1 or -2 once, then 0. Until then everything else says -12.
- If a call finds that the card is gone, its open files are closed.
- Three handles for both cards together. One current directory for each card, one list for both.
- One call at a time, in the order in which they came. A call takes `Timing::card(bytes)`. All its copies and its answer come at its end, in the order of the original.

### Quirks that are kept

- Directories can be made only in the root: -5 elsewhere.
- Making something that exists as a directory gives -4.
- Opening to write from the beginning (0x200) while another handle has the file open: -43, and all files of the card are closed.
- A write that finds the card full closes the file. The file keeps the clusters it got and the size from before the call.
- Two open handles that may write to the same file: -5.
- Names that begin with two dots cannot be deleted (-4).
- Flags of 0x0E: 1 created, 2 modified, 4 or 0x200 mode, 8 attributes of the program, 0x10 name. The mode changes only for directories (its bits 0x180F); files keep theirs.
- `*?` at the end of a name fits whatever follows in the pattern.
- To go on with a list, the pattern is taken from the new packet, at the place where it was in the first one.
- The root is listed without `.` and `..`. For these two, a list gives the real entries of the two directories.
- Bytes between the end of a file and a later write are those of erased memory (0xFF). On a used card the original shows old data there.

### Known differences

If an error closes a file that is being written (-43), and the card is then pulled out and put in again, the original has lost the clusters of that file for good. Here the card is read from the folder again, so they are free: the information then says 1 KB or more free than the original.

If the current directory (sceMcChdir) is deleted and a new file takes its entry, the original reads whatever is there as a directory: -5, -70 (which closes all files) or -4. Here names without `/` at the begin give -4 then. The game never changes the directory.

### Room

8 MB: 8001 clusters of 1024 bytes, one of them is the root's. A formatted card has 8000 free. Two entries take one cluster, so each second entry of a directory costs one; a new directory takes one itself.

### The folder

`Outside::card_folder(slot)` names it; empty: no card. One file for each file with nothing but its bytes, one folder for each directory. The names are those of the card. What Windows does not allow is written as `%` and two digits: `\ : * ? " < > | ~ % /`, control characters, bytes above 0x7E, a dot at the begin or end, a blank at the end, the first letter of device names (`CON`, `NUL.txt`), and of names that the folder uses itself. Two names that differ only in capitals get `%=2`, `%=3` at the end.

`_card_index.txt` has what a file cannot carry. Two lines for each entry: the path, then in hexadecimal place in the directory, mode, attributes, size, created, modified. The first two lines are a title and `formatted` or `unformatted`.

- A folder that is empty is a new, unformatted card, and so is one that is not there if the folder above it is.
- A folder that cannot be listed, a file in it that cannot be read (another program has it open and lets nobody else near it), or a drive that is away: then there is no card (-11, -12), and the game says so in its own words. Never a new or a half card, because the game would offer to format it or write over what it does not see. It is looked at again once a second, and the log says which file it is. What the original says for a card with a sector that cannot be read was not looked up.
- Files that are not in the index are shown with usual attributes and the time at which they were found. So the files of another program's folder card can be copied in, also while the game runs: when a menu asks for the card after more than a second without a question, names, sizes and times of the folder are compared with what was read or written last. If they differ, the information says -1 once, as for a card that was exchanged.
- What is not the card's is not shown, and removed only together with the directory it is in: `_pcsx2_*`, names that begin with a dot or `~`, `desktop.ini`, `Thumbs.db`, and files that Windows marks as its own. The game counts the files of its directories, so one of these would hide a save from it. PCSX2's own index is not read, so its times are lost.
- The size is always that of the file. An entry whose file is gone is free.
- Files that do not fit on 8 MB are not shown and not touched.

### When it is written

The card is in memory; the folder follows at the end of each call that changes something. A file that is open and was written to is left out until close or flush. Until then the folder has the old save, also when the game has already opened it to write from the beginning.

If the host refuses to delete a save for longer than a second, the operation fails before the index is replaced. The next access reloads the folder. A missing file already counts as deleted.

Each file is written as `<name>.new~`, closed, and then it takes the place of the old one. Then removed files are removed, and the index is replaced in the same way, last. If this is cut off, the folder has each file either old or new. The next start removes `*.new~` and corrects what the index says. Only a renamed directory loses its attributes and times if the cut comes between the two steps.

On Windows a save is on the disk itself before it takes the place of the old one (`FlushFileBuffers`), so a power cut after "save successful" costs neither. Elsewhere that depends on the file system.

Other programs open a file for a moment right after it was written (virus scanners, programs that synchronise folders). So what Windows refuses for such a reason is tried again for a second: reading, writing and deleting. The game replaces a recording by deleting its files one after the other, and one refusal in the middle would leave half of it.

A file or folder of the computer that the card does not know is never written over: somebody has put it there since the folder was read. Then, and if the computer refuses to write, the call gives -57 and the files of the card are closed; the next question for the card reads the folder again. The number is chosen from those that MCMAN has for errors of the card.

### Needed from outside

MCSERV fetches what is to be written (0x06) and new attributes (0x0E) from the main memory by itself. That goes through
`Outside::read_main`; if the program answers false, the call stops with a message.

## Tests

`tests/test_*.cpp` need nothing of the game's; `CMakeLists.txt` builds them.

`tests/build.sh <ps2xIOP with the recorder> <build folder> [compiler]` also builds the comparisons. They need files that are not
in the repository: the game's modules, and the system's, which are in its `IOPRP300.IMG`. The recorder is a change to ps2xIOP that is not public yet, so they cannot be built from
public sources at the moment.

| Program | Compares with | How |
|---|---|---|
| `compare_heap` | SYSMEM | the functions themselves, on random calls |
| `compare_disc` | CDVDFSV and CDVDMAN | a drive of the test's stands in for the hardware |
| `compare_file3` | `file3.irx`, or `file.irx` if the folder has that | an archive that the test makes up, requests at any moment |
| `compare_drive` | CDVDFSV, CDVDMAN and `file3.irx` or `file.irx` together | calls to the disc service while FILE3 reads, and the other way round |
| `compare_pads` | `sio2man`, `dbcman`, `sio2d`, `ds1o`, `ds2o` | pads that come and go |
| `compare_cards` | `sio2man`, `mcman`, `mcserv` | a card in memory that the original formats itself |
| `replay_session` | a recording made with `PS2X_IOP_RECORD` | the whole second processor at once, call by call |

Results, all without a difference except where it says so:

| Program | What was compared |
|---|---|
| `replay_session` | Two sessions of the game, see below |
| `compare_heap` | 2,000,000 calls |
| `compare_disc` | 288,000 calls, 962,579 copies with 2,940,408,844 bytes, with the modules of the American and again with those of the Japanese disc. The version in the answer to the start is left out |
| `compare_file3` | `file3.irx`: 500 sessions with 65,702 random requests, 11,425 of them in the middle of a read. `file.irx`: 500 sessions with 71,346, 13,352 |
| `compare_drive` | 15,000 calls while FILE3 reads, 2,190 refusals of FILE3. With the modules of the Japanese disc: 15,000 calls, 1,398 refusals of FILE |
| `compare_pads` | 144,395 calls, 135,820 reports, 195,452 commands to pads |
| `compare_cards` | 19,039 calls. Rare random orders of calls still end in one of the two known differences in the chapter on the cards |

The two sessions:

| | Menu, a stage, a boss, the hub | Many stages, two saves |
|---|---|---|
| Length | 534 s | 1,052 s |
| Answers of all services | 34,233 | 67,360 |
| File requests | 1,158 with 65,667,919 bytes | 1,996 with 109,500,793 bytes |
| Reports of pads | 31,932 | 62,843 |
| Calls to the memory card | 215 | 856 |
| Pages that the original wrote to the card | none | 848 |
| Files and directories on the card at the end | 10 | 10 |

The sound driver runs on its own clock there, so the envelopes in its answers are those of a slightly different moment;
`sound/tests/compare` compares it exactly. No session calls the disc service, creates or deletes a file on the card, or formats one.

The comparisons need a ps2xIOP in which LWR directly behind LWL sees what LWL has loaded. The originals read unaligned words that
way (`mcman`, `sio2d`, CDVDMAN, CDVDFSV).

