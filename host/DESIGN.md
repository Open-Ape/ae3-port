# Host boundary

## Ownership and layers

1. Native game code calls `openape::host` directly. The library exposes C++20 value types,
   checked spans and service objects. It has no EE dispatcher, runtime headers or game data.
2. A frontend owns the mounted files, card instances, pad latches, event sources and RAM.
   It chooses the filesystem paths, publishes input, drives timing and consumes completions.
3. The offline fixture reader and its test DLL sit outside the library. They translate
   recorded state into one native call. A future runtime adapter will be a separate consumer.

| SDK family | Current host contract | Frontend responsibility |
| --- | --- | --- |
| `sceCd*` | `DiscFile` accepts a trusted read-only file or image. Submit a byte range or 2,048-byte sectors. One request stays busy until consumed. | Resolve guest names, map disc extents and dispatch guest completion. |
| `scePad*` | One `Pad` per port. Publish before signaling the sampling boundary. Read a stable snapshot until the next publication. Disconnect clears held bits and centers axes. | Map device input, invert held bits for active-low protocols and encode SDK packets. |
| `sceMc*` | Each `MemoryCard` owns a separate in-memory namespace. Whole-file read, replace and erase operate on case-sensitive relative keys. Default payload capacity is 8 MiB. | Map slot and device prefixes, handles, asynchronous completion, metadata and any future persistence. |
| `sceGsSync*` | `SyncEvents` has separate counters for vblank start, vblank end and draw completion. A wait after a sampled count observes even an intervening signal. | Drive the guest clock and signal actual draw completion. Keep presentation independent of guest timing. |

Disc requests use 64-bit byte offsets and transfer 1 byte to 32 MiB. An accepted request
returns `pending`. Use `poll()` or `wait()` on the owner thread to take the result once.
A short read returns no partial data. The worker owns its buffer and never writes guest
RAM. Destruction waits for an outstanding operation. The adapter must revalidate the
destination at completion, then copy the bytes before delivering the guest event.

Card operations are serialized by the owner. Keys are at most 255 bytes and reject
empty components, dot components, backslashes, colons and NULs. They never reach OS
path resolution. An unsuccessful replacement preserves the previous file. The owner can use
`write_files` for a save with companion files. This operation rejects duplicate keys,
checks capacity against the final combined size and stages the entire set before publication. Capacity
counts payload bytes only. Closing the session discards the card. A future persistent
store needs explicit opt-in and a separate, isolated data location.

Pad and event methods synchronize between threads. Publish input before vblank start,
then signal vblank end separately. The caller controls ordering and must stop waiters
before destroying the events. The library supplies no frame timer or implicit device.
Status names describe host outcomes. A per-SDK mapping must verify numeric return codes,
callback order and busy behavior against the reference.

`NtscTime` converts caller-supplied work ticks and complete interlaced frames to
one guest timestamp. The bus runs at 147,456,000 Hz and the field rate is
60,000/1,001 Hz. The conversion preserves fractional ticks across frames.
`next_vblank_end()` returns the bus deadline for the next field start plus
22.5 lines of blanking. The frontend determines work costs, counts completed
frames and delivers interrupts. Sampling a timestamp never waits or advances it.

## Native boot functions

These addresses refer to SCUS_975.01. Descriptive names identify the behavior of
unnamed entries. Each **Yes** in the decomp column means the existing EE source
passed `tools/check_one.sh --diff` with zero unresolved fields. The last column
counts private Release runner recordings compared with the Windows x64 host DLL.
The two checks measure different things.

| US address | Name | Decomp matched? | Host port | Fixture pass |
| --- | --- | --- | --- | --- |
| `0x001004A8` | VFI path CRC-16 | Yes | `vfi_crc16` | 35/35 |
| `0x001005A4` | Previous path component | Yes | Folded into `VfiIndex::find` | Via path lookup |
| `0x00100600` | Basename | Yes | Folded into `VfiIndex::find` | Via path lookup |
| `0x00100654` | Check ancestor names | Yes | Folded into `VfiIndex::find` | Via path lookup |
| `0x0010070C` | Find VFI file record | Yes | `VfiIndex::find`, bridge returns guest pointer | 15/15 |
| `0x001008E0` | Probe VFI header | Yes | `vfi_header` | 1/1 |
| `0x0010091C` | Find file-table byte offset | Yes | `VfiIndex::find`, `VfiFile::record_offset` | 15/15 |
| `0x00100958` | Resolve sector and size | Yes | `VfiIndex::at` | 15/15 |
| `0x0036C810` | Separate-buffer DEFLATE | Yes | `inflate_asset` | Via five `0x0036CC44` calls |
| `0x0036C8EC` | In-place DEFLATE via scratch buffer | Yes | `expand_sz` | 15/15 |
| `0x0036C9FC` | Move compressed input to tail | Yes | Replaced by temporary output | Via two large calls |
| `0x0036CB04` | Inflate while at least 256 KiB remain | Yes | Folded into `expand_sz` | Via two large calls |
| `0x0036CB84` | Finish large expansion | Yes | Folded into `expand_sz` | Via two large calls |
| `0x0036CC3C` | Read expanded size | Yes | `asset_size` | 15/15 |
| `0x0036CC44` | Tail call to separate-buffer decoder | Yes | `inflate_asset` | 5/5 |
| `0x0036CC58` | Dispatch in-place expansion | Yes | `expand_sz` | 15/15, including two large |
| `0x003D1888` | zlib inflate | Yes | Host zlib dependency | Via decoders |
| `0x003D5AB8` | Adler-32 | Yes | `adler32` | 3/3, null initialization |

The 134 passing recordings include nested calls and repeated inputs. Indirect rows
add no cases to that total. The first 15 CRC recordings used an exclusive end of
`0x00100530`. A repeat used the exact end `0x00100518` for 20 more. All 35 returned
to the caller with no callee events or RAM changes.

Three boot sessions reached Adler initialization with
null input. Separate nonempty checks cover synthetic vectors, the US executable
(`0x0882435b`) and archive checksums. The runner executes recompiled EE routines.
Physical hardware, PAL and a live replacement remain untested.

### Disc index

[VfiIndex](include/openape/vfi.hpp) accepts already-read VFI version 1 metadata.
The header probe exposes the two words at +8 and +12 after checking the magic.
Parsing checks offsets, record lengths, terminated names, directory subtree and
parent relationships, and sorted hash entries pointing to distinct file records.
The caller can pass the archive length to check every payload extent. The index
owns its metadata. Disc sector numbers are relative to the archive, so the frontend
must check the containing image extent before adding the archive base.

Lookup strips leading slashes and collapses runs of internal slashes. It uses
reflected CRC-16 with polynomial `0x8408` and seed `0xffff`. A binary search finds
the first equal hash, then exact case-sensitive file and directory components
resolve collisions. Only complete paths are accepted. No device prefix translation,
extension fallback or filesystem access occurs. A miss returns an empty optional.
The EE pointer form returns zero on a miss and the byte-offset form returns -1.
The first file has offset zero.

### Boot assets

[The asset API](include/openape/asset.hpp) reads a little-endian expanded size and
uses raw DEFLATE starting at byte four. `inflate_asset` rejects overlapping spans
and accepts excess output capacity. An embedded resource can omit the checksum.
The archive API `expand_sz` takes a writable span containing the packed prefix.
It verifies the exact output length and big-endian Adler-32 immediately after the
stream before copying bytes back. Both APIs require a complete stream. These are
deliberately stricter checks than the EE wrappers perform on malformed input.
The caller bounds allocation with the destination capacity.

The EE dispatcher selects its staged path above `0x40000` stored bytes. Host
temporary output avoids moving the compressed input during expansion and costs
one expanded buffer. The implementation omits guest allocator calls, their
scratch writes, zlib's internal state, the guest error-string global and timing.

A separate read-only US disc sweep compared the captured index with the selected
ISO, walked the directory subtrees independently and checked the native offset,
sector and size for all 3,994 paths. All 1,706 `.sz` entries agreed with Python
zlib byte for byte across 953,744,306 expanded bytes. This is a host cross-check
outside the recorded EE case counts.

## ABI rules

- Store guest addresses in 32-bit fields. A physical `GuestOffset` indexes exactly
  `0x02000000` bytes. `guest_range` checks the image size, a power-of-two alignment and
  `length <= size - offset` after checking the offset. An empty range may end at the
  image boundary. A returned span borrows the image and expires when the owner replaces it.
- Resolve null semantics per signature before mapping. Physical byte zero is valid.
  The fixture adapter permits only the main RAM segments accepted by fncheck
  (top three bits 0, 1, 4 or 5), then validates the low 29 bits. Keep scratchpad, MMIO,
  other aliases and function addresses separate. Never truncate a host pointer into RAM.
- Read little-endian fields at documented offsets using byte copies or explicit decoders.
  Verify size, alignment and offsets with static assertions for any fixed-layout mirror.
  Avoid native pointers, `long`, host vtables, compiler bit fields and unaligned casts in
  guest records. Track globals, function tables and constructor order per executable.
- Express 128-bit registers as two 64-bit words or four 32-bit lanes with the low word
  first in memory. Preserve lanes outside the operation's write mask. Decode the recorder's
  high-half-first hex text explicitly. Check each argument's signedness, extension, register
  or stack slot and every return lane before enabling a wrapper.
- Preserve binary32 bit patterns at the boundary, including signed zero. Keep FP contraction
  and fast math disabled. Round at documented EE operation boundaries. Test conversions,
  subnormal handling, saturation, exceptional inputs, the accumulator and control flags
  against the reference. Host compiler flags alone cannot reproduce EE FP semantics.
  The current native boot routines use integer arithmetic only.

## Recorded function cases

The on-disk fixture is the existing **PS2X_FNCHECK format 1**. No conversion or copy is
needed. [The synthetic generator](tests/cases.py) creates a complete example for CTest.

- `pages.idx` contains one 32-hex-digit ID and hexadecimal byte offset per line.
  Each offset points to a 4,096-byte block in `pages.bin`. IDs are opaque. The reader
  checks indices, sizes and references without recomputing the recorder's hashes.
- `captures/<FUNC>_<session>_<n>.json` contains `format`, `fn`, exclusive `end`, `how`,
  `session`, `ra0`, `sp0`, `pagelist`, `entry`, `events`, `final` and `final_delta`.
  Each of the 32 list blocks holds 256 raw 16-byte IDs in order. Resolving all 8,192
  IDs gives the 32 MiB entry image. The reader maps the store read-only.
- Each context has 32 GPRs as 32-digit hex strings, `hi/lo/hi1/lo1` as 16-digit hex
  strings, and unsigned 32-bit `pc`, `sa`, `fcr31`, `facc` and 32 `fpr` values.
  FP fields contain raw bits. Contexts retain both halves of each GPR.
- Each ordered event records `kind` (call or jump), `source`, `target`, `ret_pc`, `ret_sp`,
  contexts `at` and `ret`, and the callee's `delta` relative to its pre-call RAM.
  A delta is an ordered list of nonoverlapping `[physical_offset, "hex bytes"]` pairs.
  Merged ranges can include unchanged bytes. Apply `final_delta` independently to entry
  RAM to obtain the expected image. Adding event deltas again would double-count writes.

The US Adler-32 checker uses the low 32 bits of `a0/a1/a2` for the seed, buffer address
and length. Null returns 1 even for nonzero length. Empty non-null input preserves the
seed. The native return must equal the low 64 bits of `v0`, with the checksum zero-extended.
It checks the return PC and SP, preserved low 64 bits of `s0–s7/gp/sp/fp/ra`, `f20–f31`
and RAM outside `[sp0 - 0x70, sp0)`. This interval covers the routine's 48-byte frame
and two nested 32-byte libgcc frames. The checker requires an ordinary RAM stack.

If dispatched helper events are present, expect two `__umoddi3` calls per 5,552-byte
block. Check sites, return locations, divisor, remainder and stack-only effects.
Direct calls can leave the event list empty. Host code computes remainders locally.
No external I/O or general callee execution occurs. Caller-saved temporaries, full EE
instruction state and timing are outside this behavioral comparison.

The VFI checker compares return values, optional output words, saved registers
and all RAM outside the observed stack frames (128 bytes at `0x0010070C` and
144 at `0x0010091C`). The size probe permits no writes. Decoder comparisons check
the observed `v0`, saved registers and the full expanded destination. For separate
buffers they also check the input and any unused destination tail. The recorder
sees the tail jump into `0x0036C810` under the wrapper's original entry address.
Each recording is replayed from its own entry image. The comparison ignores
unrelated RAM writes during decoder calls, including EE allocator bookkeeping.

## Planned runtime A/B adapter

1. Select a versioned signature by ELF name, entry and verified CRC. Begin with the US
   range `[0x003D5AB8, 0x003D5C48)`. Verify PAL separately. Retain the original handler
   before registering the opt-in override. Count wrapper hits, bypasses and fallbacks.
   Audit generated direct calls and tail jumps that can skip dispatch.
2. Start in shadow mode. Capture inputs once, run the reference on live state and the
   native candidate on isolated inputs, then compare observable effects. Keep the
   reference authoritative on failure. Replay recorded external effects for future
   callers so a comparison cannot duplicate card writes, disc requests or callbacks.
3. Only enable replacement after validating the signature and all ranges before mutation.
   Commit documented outputs once, preserve live lanes, set the return PC and hand
   control back through the runtime's scheduler. On unsupported inputs fall back before
   any writes. Defer callbacks, yields, interrupts and mid-function resumes until their
   full continuation state and ordering can be restored.
4. Record native fixture results, EE behavioral results, PS2 byte matches and live
   fallback counts separately. The asynchronous asset queue and its I/O callbacks
   still require ordered runtime tests.
