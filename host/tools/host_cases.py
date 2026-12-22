"""Read private reape3 PS2X_FNCHECK format 1 cases and compare native boot services."""

import argparse
import ctypes as ct
from collections import Counter
from dataclasses import dataclass
import json
import mmap
import os
from pathlib import Path
import re
import struct
import sys

PAGE = 4096
RAM = 32 * 1024 * 1024
ADLER = 0x003D5AB8
CRC, FIND, HEADER, OFFSET, EXTENT = 0x1004A8, 0x10070C, 0x1008E0, 0x10091C, 0x100958
INFLATE, SMALL, SIZE, WRAPPER, EXPAND = 0x36C810, 0x36C8EC, 0x36CC3C, 0x36CC44, 0x36CC58
VFI = (CRC, FIND, HEADER, OFFSET, EXTENT)
ASSETS = (INFLATE, SMALL, SIZE, WRAPPER, EXPAND)


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def uint32(value):
    require(type(value) is int and 0 <= value < 2**32, "expected uint32")
    return value


def hex_bytes(value, size=None):
    require(isinstance(value, str) and len(value) % 2 == 0 and
            (size is None or len(value) == 2 * size) and re.fullmatch("[0-9a-fA-F]+", value),
            "invalid hex field")
    return bytes.fromhex(value)


def context(ctx):
    for field in ("pc", "sa", "fcr31", "facc"):
        uint32(ctx[field])
    for field in ("hi", "lo", "hi1", "lo1"):
        hex_bytes(ctx[field], 8)
    for field in ("gpr", "fpr"):
        require(isinstance(ctx[field], list) and len(ctx[field]) == 32, "bad register count")
    for value in ctx["gpr"]:
        hex_bytes(value, 16)
    for value in ctx["fpr"]:
        uint32(value)


def reg(ctx, index):
    return int(ctx["gpr"][index][-16:], 16)


def ranges(delta):
    require(isinstance(delta, list), "expected a RAM delta")
    end = 0
    for address, value in delta:
        require(end <= uint32(address) < RAM and len(value) <= 2 * (RAM - address),
                "overlapping or out-of-range RAM delta")
        data = hex_bytes(value)
        end = address + len(data)
        yield address, data


def validate(record):
    require(uint32(record["format"]) == 1, "unsupported capture format")
    require(uint32(record["fn"]) < uint32(record["end"]) <= RAM, "bad function range")
    require(record["how"] in ("call", "jump", "scheduler") and isinstance(record["session"], str),
            "invalid entry metadata")
    start, end = record["entry"], record["final"]
    context(start)
    context(end)
    require(start["pc"] == record["fn"] and
            reg(start, 31) & 0xffffffff == uint32(record["ra0"]) == end["pc"] and
            reg(start, 29) & 0xffffffff == uint32(record["sp0"]) == reg(end, 29) & 0xffffffff,
            "inconsistent entry or return")
    require(isinstance(record["events"], list), "invalid event list")
    for event in record["events"]:
        require(event["kind"] in ("call", "jump"), "unknown event kind")
        for field in ("source", "target", "ret_pc", "ret_sp"):
            uint32(event[field])
        context(event["at"])
        context(event["ret"])
        require(event["ret"]["pc"] == event["ret_pc"] and
                (reg(event["ret"], 29) & 0xffffffff) == event["ret_sp"] ==
                (reg(event["at"], 29) & 0xffffffff), "inconsistent event return")
        for _ in ranges(event["delta"]):
            pass
    for _ in ranges(record["final_delta"]):
        pass


@dataclass
class Case:
    record: dict
    ram: bytearray

    def expected_ram(self):
        result = self.ram.copy()
        for address, data in ranges(self.record["final_delta"]):
            result[address:address + len(data)] = data
        return result


class PageStore:
    def __init__(self, folder):
        self.folder = Path(folder)

    def __enter__(self):
        self.offsets = {}
        size = (self.folder / "pages.bin").stat().st_size
        require(size and size % PAGE == 0, "truncated page store")
        with (self.folder / "pages.idx").open(encoding="ascii") as index:
            for line in index:
                key, offset = line.split()
                key, offset = hex_bytes(key, 16), int(offset, 16)
                require(key not in self.offsets and offset % PAGE == 0 and 0 <= offset <= size - PAGE,
                        "invalid page index")
                self.offsets[key] = offset
        with (self.folder / "pages.bin").open("rb") as data:
            self.pages = mmap.mmap(data.fileno(), 0, access=mmap.ACCESS_READ)
        return self

    def __exit__(self, *args):
        self.pages.close()

    def block(self, key):
        require(key in self.offsets, "missing page")
        offset = self.offsets[key]
        return self.pages[offset:offset + PAGE]

    def load(self, path):
        record = json.loads(path.read_text(encoding="utf-8"))
        validate(record)
        ids = record["pagelist"]
        require(isinstance(ids, list) and len(ids) == 32, "expected 32 page lists")
        ram = bytearray(RAM)
        view = memoryview(ram)
        offset = 0
        for key in ids:
            table = self.block(hex_bytes(key, 16))
            for pos in range(0, PAGE, 16):
                view[offset:offset + PAGE] = self.block(table[pos:pos + 16])
                offset += PAGE
        return Case(record, ram)


def bind_adler(path):
    function = ct.CDLL(str(path.resolve())).replay_adler32
    function.argtypes = [ct.POINTER(ct.c_uint8), ct.c_size_t, ct.c_uint32, ct.c_uint32,
                         ct.c_uint32, ct.POINTER(ct.c_uint32)]
    function.restype = ct.c_int
    return function


def check_saved(r):
    start, end = r["entry"], r["final"]
    for index in (*range(16, 24), 28, 29, 30, 31):
        require(reg(start, index) == reg(end, index), f"changed saved register r{index}")
    require(start["fpr"][20:] == end["fpr"][20:], "changed saved FPR")


def check_adler(case, function):
    r = case.record
    require(r["fn"] == ADLER, "unsupported function")
    start, end = r["entry"], r["final"]
    seed, address, length = (reg(start, i) & 0xffffffff for i in (4, 5, 6))
    result = ct.c_uint32()
    ram = (ct.c_uint8 * len(case.ram)).from_buffer(case.ram)
    expected = case.expected_ram()
    require(function(ram, len(ram), seed, address, length, ct.byref(result)) == 0,
            "unsupported guest buffer")
    require(result.value == reg(end, 2), f"v0 mismatch, native returned {result.value:08x}")
    check_saved(r)

    # The matched EE code computes the two moduli via __umoddi3. The native
    # function performs the arithmetic directly, with no external side effects.
    events = r["events"]
    if events:
        require(address and len(events) == 2 * ((length + 5551) // 5552), "unexpected call count")
    sp = r["sp0"]
    require(0x70 <= sp <= RAM, "unsupported stack")
    for i, event in enumerate(events):
        require(event["kind"] == "call" and event["target"] == 0x004233F8 and
                event["source"] == (0x003D5C04, 0x003D5C14)[i % 2], "unexpected callee")
        require(event["ret_pc"] == event["source"] + 8 and event["ret_sp"] == sp - 0x30 and
                reg(event["at"], 5) == 65521 and
                reg(event["ret"], 2) == reg(event["at"], 4) % 65521, "bad remainder event")
        for addr, data in ranges(event["delta"]):
            require(sp - 0x70 <= addr and addr + len(data) <= sp, "non-stack callee write")

    # Only the observed Adler frame and two nested libgcc frames are scratch.
    before, after = memoryview(case.ram), memoryview(expected)
    require(before[:sp - 0x70] == after[:sp - 0x70] and before[sp:] == after[sp:],
            "unexpected RAM effect")


def bind_boot(path):
    lib = ct.CDLL(str(path.resolve()))
    data, word, fields = ct.POINTER(ct.c_uint8), ct.c_uint32, ct.POINTER(ct.c_uint32)
    lib.replay_vfi_crc.argtypes = [ct.c_char_p]
    lib.replay_vfi_crc.restype = word
    lib.replay_vfi_header.argtypes = [data, fields]
    lib.replay_vfi_file.argtypes = [data, word, ct.c_char_p, word, fields]
    lib.replay_asset_size.argtypes = [data]
    lib.replay_asset_size.restype = word
    lib.replay_inflate_asset.argtypes = [data, word, data, word]
    lib.replay_expand_sz.argtypes = [data, word, word]
    return lib


def physical(pointer, length, alignment=1):
    offset = pointer & 0x1fffffff
    require(pointer and pointer >> 29 in (0, 1, 4, 5) and offset % alignment == 0
            and 0 <= length <= RAM - offset, "unsupported guest range")
    return offset


def cstring(ram, pointer):
    start = physical(pointer, 1)
    end = ram.find(b"\0", start)
    require(end >= 0, "unterminated path")
    return bytes(ram[start:end])


def buffer(data, start, length):
    return (ct.c_uint8 * length).from_buffer(data, start)


def check_result(r, value):
    require(reg(r["final"], 2) == value & 0xffffffffffffffff,
            f"v0 mismatch, native returned {value:#x}")
    check_saved(r)


def check_vfi(case, lib):
    r, ram = case.record, case.ram
    fn = r["fn"]
    require(fn in VFI, "unsupported VFI function")
    a, b, c, d = (reg(r["entry"], i) & 0xffffffff for i in range(4, 8))
    fields = (ct.c_uint32 * 2)()
    outputs = ()
    if fn == CRC:
        value = lib.replay_vfi_crc(cstring(ram, a))
    elif fn == HEADER:
        value = lib.replay_vfi_header(buffer(ram, physical(a, 16, 4), 16), fields)
        outputs = (b, c)
    else:
        base = physical(a, 32, 4)
        file_table, _, length = struct.unpack_from("<III", ram, base + 20)
        physical(a, length)
        name = None if fn == EXTENT else cstring(ram, b)
        offset = lib.replay_vfi_file(buffer(ram, base, length), length, name, b, fields)
        require(offset != -2, "invalid VFI index")
        if fn == FIND:
            value = 0 if offset < 0 else a + file_table + offset
            # The EE return lane contains a sign-extended 32-bit pointer.
            value = ct.c_int32(value).value
        elif fn == OFFSET:
            value = offset
        else:
            value = -1 if offset < 0 else 0
            outputs = (c, d)
    check_result(r, value)

    expected = case.expected_ram()
    if value == 0:
        for pointer, field in zip(outputs, fields):
            if pointer:
                pos = physical(pointer, 4, 4)
                require(struct.unpack_from("<I", expected, pos)[0] == field, "VFI output mismatch")
                expected[pos:pos + 4] = ram[pos:pos + 4]
    frame = {FIND: 0x80, OFFSET: 0x90}.get(fn, 0)
    if frame:
        sp = r["sp0"]
        require(frame <= sp <= RAM, "unsupported stack")
        expected[sp - frame:sp] = ram[sp - frame:sp]
    require(expected == ram, "unexpected VFI RAM effect")


def check_asset(case, lib):
    r, ram = case.record, case.ram
    fn = r["fn"]
    require(fn in ASSETS, "unsupported asset function")
    a, length, c, d = (reg(r["entry"], i) & 0xffffffff for i in range(4, 8))
    if fn == SIZE:
        size = lib.replay_asset_size(buffer(ram, physical(a, 4, 4), 4))
        check_result(r, ct.c_int32(size).value)
        require(case.expected_ram() == ram, "unexpected size probe write")
        return

    source = physical(a, length)
    expected = case.expected_ram()
    if fn in (INFLATE, WRAPPER):
        dest = physical(c, d)
        require(source + length <= dest or dest + d <= source, "overlapping guest buffers")
        result = ram[dest:dest + d]
        status = lib.replay_inflate_asset(buffer(ram, source, length), length,
                                          buffer(result, 0, d), d)
        require(ram[source:source + length] == expected[source:source + length],
                "changed compressed input")
    else:
        dest = physical(a, max(c, length))
        require(length >= 4 and struct.unpack_from("<I", ram, source)[0] == c,
                "inconsistent output size")
        result = ram[dest:dest + max(c, length)]
        status = lib.replay_expand_sz(buffer(result, 0, len(result)), len(result), length)
        del result[c:]
    require(status in (0, 1), "native decoder failed to run")
    check_result(r, status)
    # EE allocator, temporary, scheduler and stack writes are outside this API.
    require(result == expected[dest:dest + len(result)], "expanded bytes mismatch")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", type=Path, default=os.getenv("PS2X_FNCHECK_DIR") or None)
    parser.add_argument("--optional", action="store_true", help="skip an absent private directory")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--validate", action="store_true", help="load all recordings without executing")
    mode.add_argument("--adler", type=Path, metavar="LIB", help="run only 003D5AB8 cases via openape_cases")
    mode.add_argument("--replay", type=Path, metavar="LIB", help="run all supported native cases")
    args = parser.parse_args()
    if args.optional and (args.dir is None or not args.dir.exists()):
        print("Private fncheck directory unavailable, skipping")
        return 77
    folder = args.dir or Path("fncheck")
    selected = (ADLER,) if args.adler else (ADLER, *VFI, *ASSETS)
    prefixes = tuple(f"{fn:08X}_" for fn in selected)
    paths = sorted(p for p in (folder / "captures").glob("*.json")
                   if args.validate or p.name.upper().startswith(prefixes))
    require(paths, "no matching captures")
    adler = bind_adler(args.adler or args.replay) if not args.validate else None
    lib = bind_boot(args.replay) if args.replay else None
    totals, failures = Counter(), Counter()
    with PageStore(folder) as store:
        for path in paths:
            label = path.name[:8].upper()
            totals[label] += 1
            try:
                case = store.load(path)
                fn = case.record["fn"]
                require(label == f"{fn:08X}", "filename does not match recorded function")
                if args.validate:
                    continue
                if fn == ADLER:
                    check_adler(case, adler)
                elif fn in VFI:
                    check_vfi(case, lib)
                else:
                    check_asset(case, lib)
            except (KeyError, ValueError, TypeError, OSError, struct.error) as error:
                failures[label] += 1
                print(f"{path.name} FAILED: {error}", file=sys.stderr)
    for label, count in totals.items():
        print(f"{label}  {count - failures[label]}/{count}")
    print(f"{len(paths) - sum(failures.values())}/{len(paths)} "
          f"{'captures loaded' if args.validate else 'native checks passed'}")
    return int(bool(failures))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, AttributeError) as error:
        sys.exit(str(error))
