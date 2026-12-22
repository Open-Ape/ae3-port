"""Synthetic recorder directory. Nothing here is extracted from the game."""

import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import host_cases as cases


def context(pc, **registers):
    gpr = ["0" * 32] * 32
    for name, value in registers.items():
        gpr[int(name[1:])] = f"{value:032x}"
    return dict(pc=pc, gpr=gpr, fpr=[0] * 32, sa=0, facc=0, fcr31=0,
                **dict.fromkeys(("hi", "lo", "hi1", "lo1"), "0" * 16))


def fixture(folder):
    blocks = {}

    def put(data):
        # The reader treats 16-byte block IDs as opaque keys, like fncheck.
        key = hashlib.sha256(data).digest()[:16]
        blocks[key] = data
        return key

    blank = put(bytes(4096))
    empty_list = put(blank * 256)
    # The input straddles both a page and a page-list block boundary.
    left = put(blank * 255 + put(bytes(4092) + b"Wiki"))
    right = put(put(b"pedia" + bytes(4091)) + blank * 255)
    with (folder / "pages.idx").open("w") as index, (folder / "pages.bin").open("wb") as data:
        for key, block in blocks.items():
            print(key.hex(), f"{data.tell():x}", file=index)
            data.write(block)

    fn, sp, ra = 0x003D5AB8, 0x1fff000, 0x123400
    start = context(fn, r4=1, r5=0x800ffffc, r6=9, r29=sp, r31=ra, r16=1 << 100)
    end = context(ra, r2=0x11e60398, r29=sp, r31=ra, r16=1 << 100)
    events = []
    for source, value in [(0x003D5C04, 0x0398), (0x003D5C14, 0x11e6)]:
        events.append(dict(kind="call", source=source, target=0x004233F8,
                           ret_pc=source + 8, ret_sp=sp - 0x30,
                           at=context(source, r4=value, r5=65521, r29=sp - 0x30),
                           ret=context(source + 8, r2=value, r29=sp - 0x30),
                           delta=[[sp - 0x50, value.to_bytes(8, "little").hex()]]))
    case = dict(format=1, fn=fn, end=0x003D5C48, how="call", session="test", ra0=ra, sp0=sp,
                pagelist=[left.hex(), right.hex()] + [empty_list.hex()] * 30,
                entry=start, events=events, final=end, final_delta=[[sp - 16, "003412"]])
    (folder / "captures").mkdir()
    path = folder / "captures" / "003D5AB8_test_0.json"
    path.write_text(json.dumps(case))
    return path


class RecordedCase(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.path = fixture(self.folder)

    def load(self):
        with cases.PageStore(self.folder) as store:
            return store.load(self.path)

    def test_cross_page_input_and_stack_effect(self):
        case = self.load()
        self.assertEqual(case.ram[0xffffc:0x100005], b"Wikipedia")
        self.assertEqual(case.record["entry"]["gpr"][16], f"{1 << 100:032x}")
        self.assertEqual(case.expected_ram()[0x1ffeff0:0x1ffeff3], b"\x00\x34\x12")
        self.assertEqual(case.ram[0x1ffeff0:0x1ffeff3], bytes(3))
        cases.check_adler(case, library)

    def test_wrong_result_or_unexpected_effect(self):
        case = self.load()
        r = case.record
        r["final"]["gpr"][2] = f"{0x111e60398:032x}"
        with self.assertRaisesRegex(ValueError, "v0 mismatch"):
            cases.check_adler(case, library)
        r["final"]["gpr"][2] = f"{0x11e60398:032x}"
        r["final_delta"] = [[0x100, "ff"]]
        with self.assertRaisesRegex(ValueError, "RAM effect"):
            cases.check_adler(case, library)
        r["events"][0]["target"] = 0
        with self.assertRaisesRegex(ValueError, "unexpected callee"):
            cases.check_adler(case, library)

    def test_unmapped_segment_and_null_buffer(self):
        case = self.load()
        r = case.record
        r["entry"]["gpr"][5] = f"{0x70000000:032x}"
        with self.assertRaisesRegex(ValueError, "guest buffer"):
            cases.check_adler(case, library)
        r["entry"]["gpr"][5] = "0" * 32
        r["events"] = []
        r["final"]["gpr"][2] = f"{1:032x}"
        cases.check_adler(case, library)

    def test_invalid_input_fails_before_replay(self):
        record = json.loads(self.path.read_text())
        for changes in (dict(format=2), dict(pagelist=["0" * 32] * 32),
                        dict(pagelist=[]), dict(final_delta=[[0x1ffffff, "ffff"]]),
                        dict(final_delta=[[1, "00ff"], [2, "44"]]),
                        dict(entry={**record["entry"], "gpr": ["0" * 16] * 32})):
            with self.subTest(field=next(iter(changes))):
                self.path.write_text(json.dumps(record | changes))
                with self.assertRaises(ValueError):
                    self.load()
        (self.folder / "pages.bin").write_bytes(b"bad")
        with self.assertRaisesRegex(ValueError, "truncated"):
            self.load()

    def test_wrong_return_address_on_helper(self):
        record = json.loads(self.path.read_text())
        record["events"][0]["ret_pc"] += 4
        self.path.write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError, "event return"):
            self.load()


class BootCase(unittest.TestCase):
    def setUp(self):
        self.ram = bytearray(cases.RAM)

    def make(self, fn, args, result, writes=()):
        ra, sp = 0x4000, 0x1fff000
        entry = context(fn, r29=sp, r31=ra, **{f"r{i}": v for i, v in enumerate(args, 4)})
        final = context(ra, r29=sp, r31=ra, r2=result & 0xffffffffffffffff)
        record = dict(format=1, fn=fn, end=fn + 8, how="call", session="test",
                      ra0=ra, sp0=sp, entry=entry, final=final, events=[],
                      final_delta=[[p, b.hex()] for p, b in writes])
        cases.validate(record)
        return cases.Case(record, self.ram)

    def test_index_pointers_and_outputs(self):
        base, path, out = 0x8000, 0x6000, 0x5000
        # One record at byte offset zero, one directory at offset zero.
        index = (struct.pack("<4sIIIHHIII", b"VFI", 1, 1, 0, 1, 1, 36, 52, 64) +
                 struct.pack("<HHHHII4s", 0xad56, 0, 16, 0, 2, 91, b"x") +
                 struct.pack("<HHHH4s", 12, 12, 0, 0, b"bin"))
        self.ram[base:base + len(index)] = index
        self.ram[path:path + 5] = b"bin/x"
        for case in [
            self.make(cases.CRC, [path], 0xad56),
            self.make(cases.HEADER, [base, out, 0], 0, [(out, struct.pack("<I", 1))]),
            self.make(cases.FIND, [base, path], base + 36),
            self.make(cases.OFFSET, [base, path], 0),
            self.make(cases.EXTENT, [base, 0, out, out + 4], 0, [(out, struct.pack("<II", 2, 91))]),
            self.make(cases.EXTENT, [base, 0xffffffff, 0, 0], -1),
        ]:
            cases.check_vfi(case, boot)
        self.ram[path] = ord("B")
        cases.check_vfi(self.make(cases.OFFSET, [base, path], -1), boot)
        with self.assertRaisesRegex(ValueError, "output mismatch"):
            cases.check_vfi(self.make(cases.EXTENT, [base, 0, 0, out], 0), boot)
        with self.assertRaisesRegex(ValueError, "invalid VFI index"):
            self.ram[base + 34] = 1
            cases.check_vfi(self.make(cases.OFFSET, [base, path], -1), boot)
        with self.assertRaisesRegex(ValueError, "guest range"):
            cases.check_vfi(self.make(cases.HEADER, [cases.RAM - 4], 0), boot)

    def test_boot_buffers_and_large_archive(self):
        src, dst = 0x1000, 0x200000
        for data, level in [(b"abc" * 75, 6), (bytes(range(256)) * 1025, 0)]:
            packed = struct.pack("<I", len(data)) + zlib.compress(data, level)[2:]
            self.ram[src:src + len(packed)] = packed
            cases.check_asset(self.make(cases.SIZE, [src], len(data)), boot)
            for fn in (cases.INFLATE, cases.WRAPPER):
                # No checksum trailer and unused destination space.
                args = [src, len(packed) - 4, dst, len(data) + 4]
                cases.check_asset(self.make(fn, args, 1, [(dst, data)]), boot)
                with self.assertRaisesRegex(ValueError, "expanded bytes"):
                    cases.check_asset(self.make(fn, args, 1, [(dst, data + b"x")]), boot)
            args = [src, len(packed), len(data)]
            cases.check_asset(self.make(cases.EXPAND, args, 1, [(src, data)]), boot)
            self.ram[src + len(packed) - 1] ^= 1
            with self.assertRaisesRegex(ValueError, "v0 mismatch"):
                cases.check_asset(self.make(cases.EXPAND, args, 1, [(src, data)]), boot)


if __name__ == "__main__":
    dll = Path(sys.argv.pop(1))
    library = cases.bind_adler(dll)
    boot = cases.bind_boot(dll)
    unittest.main()
