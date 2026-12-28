"""check_interfaces.py and r5900.py, with small functions of made-up machine code."""
import importlib.util
import json
import pathlib
import struct
import tempfile
import unittest
import zlib

from gamebuild import check_interfaces, check_pointers, ir, r5900

START = 0x00100000
RETURN = [0x03E00008, 0]                      # jr $31; nop
A0, A1, V0, SP, S0 = 4, 5, 2, 29, 16


def call(target):
    return 0x0C000000 | target >> 2


def lw(to, distance, base):
    return 0x8C000000 | base << 21 | to << 16 | distance & 0xFFFF


def sw(what, distance, base):
    return 0xAC000000 | base << 21 | what << 16 | distance & 0xFFFF


def li(to, number):
    return 0x24000000 | to << 16 | number & 0xFFFF


def move(to, what):
    return what << 21 | to << 11 | 0x2D       # daddu to, what, $0


class Program:
    """Functions one behind the other, each in 0x100 bytes."""

    def __init__(self, *functions):
        self.memory = [word for f in functions for word in [*f, *[0] * (64 - len(f))]]
        self.sections = {".text": (START, 4 * len(self.memory), 1)}
        self.starts = [START + 0x100 * i for i in range(len(functions) + 1)]

    def words(self, start, end):
        return tuple(self.memory[(start - START) // 4:(end - START) // 4])


def image(*entries):
    """game.json for functions with these arguments and results."""
    return check_interfaces.Image({"missing": {}, "functions": {
        f"{START + 0x100 * i:08X}": {"name": name, "type": "?", "in": places.split(), "out": out}
        for i, (name, places, out) in enumerate(entries)}})


def check(program, described):
    found = check_interfaces.Check(described, r5900.functions(program, program.starts))
    found.arguments()
    found.results()
    found.leftovers()
    return [line[:3] for line in found.lines], found


@unittest.skipUnless(importlib.util.find_spec("rabbitizer"), "rabbitizer is not installed")
class InterfaceTest(unittest.TestCase):
    def test_argument_that_goes_through(self):
        """f calls g and has a1 from its own caller for it. g reads a1. If g declares it and f does not, f is wrong; if neither does, only g."""
        program = Program([call(START + 0x100), 0, *RETURN], [lw(V0, 0, A1), *RETURN])
        lines, found = check(program, image(("f", "a0", ""), ("g", "a0 a1", "v0")))
        self.assertEqual(lines, [("argument", "00100000", "a1")])
        self.assertIn("hands it to 00100100 g", found.lines[0][3])
        lines, _ = check(program, image(("f", "a0", ""), ("g", "a0", "v0")))
        self.assertEqual(lines, [("argument", "00100100", "a1")])
        lines, _ = check(program, image(("f", "a0 a1:unused", ""), ("g", "a0 a1:64", "v0")))
        self.assertEqual(lines, [])

    def test_function_with_more_arguments(self):
        """A function with "..." stores all registers. That is no reason to declare them."""
        program = Program([0xFFA50000 | 8, 0xFFA60000 | 16, *RETURN])  # sd a1, 8(sp); sd a2, 16(sp)
        self.assertEqual(check(program, image(("print", "a0 ...", "")))[0], [])

    def test_result_that_somebody_reads(self):
        """f stores what g returns."""
        program = Program([call(START + 0x100), 0, sw(V0, 0, S0), *RETURN], [li(V0, 1), *RETURN])
        self.assertEqual(check(program, image(("f", "", ""), ("g", "", "")))[0],
                         [("result", "00100100", "v0"), ("leftover", "00100100", "v0")])
        self.assertEqual(check(program, image(("f", "", ""), ("g", "", "v0")))[0], [])

    def test_leftovers(self):
        """A number that nobody looks at is a result. One that the function uses itself, one behind a branch, one of a call and the counter of
        a loop are not."""
        own = [li(V0, 1), *RETURN]
        used = [li(V0, 1), sw(V0, 0, A0), *RETURN]
        slot = [0x10800002, li(V0, 1), *RETURN, *RETURN]  # beqz a0, +2; li v0, 1
        called = [call(START), 0, *RETURN]
        counter = [li(V0, 9), 0x2442FFFF, 0x1440FFFE, 0, *RETURN]  # li v0, 9; addiu v0, v0, -1; bnez v0, -2
        program = Program(own, used, slot, called, counter)
        entries = [(name, "a0", "left") for name in ("own", "used", "slot", "called", "counter")]
        self.assertEqual(check(program, image(*entries))[0], [("leftover", "00100000", "v0")])

    def test_square_root(self):
        """sqrt.s $f0, $f12 has another number on the PS2 than on a usual MIPS, which reads another register."""
        one = r5900.decode(0x46000000 | 12 << 16 | 0 << 6 | 4, START)
        self.assertEqual((one.reads, one.sets), (r5900.flt(12), r5900.flt(0)))


class WritesTest(unittest.TestCase):
    def test_how_far(self):
        """g writes 4 bytes at a0 + 8; f hands a0 + 16 on, and keeps a1 on its stack for a while; h does it through memset(a0, 0, 32)."""
        f = [sw(A1, 4, SP), 0x24840010, call(START + 0x100), 0, lw(A0, 4, SP), sw(0, 0, A0), *RETURN]
        g = [move(S0, A0), sw(0, 8, S0), *RETURN]
        h = [li(6, 32), call(START + 0x300), 0, *RETURN]
        program = Program(f, g, h, RETURN)
        self.assertEqual(r5900.extents(program, program.starts, [START + 0x300]),
                         {START: {0: 28, 1: 4}, START + 0x100: {0: 12}, START + 0x200: {0: 32}, START + 0x300: {}})

    def test_how_far_it_is_read(self):
        """The same for loads: g reads 4 bytes at a0 + 8 and writes further on, f hands a0 + 16 on, h does it through memcpy(a0, a1, 32)."""
        f = [0x24840010, call(START + 0x100), 0, *RETURN]
        g = [lw(V0, 8, A0), sw(0, 40, A0), *RETURN]
        h = [li(6, 32), call(START + 0x300), 0, *RETURN]
        program = Program(f, g, h, RETURN)
        self.assertEqual(r5900.extents(program, program.starts, [START + 0x300], reads=True),
                         {START: {0: 28}, START + 0x100: {0: 12}, START + 0x200: {1: 32}, START + 0x300: {}})

    def test_variables(self):
        """`pair` has 8 bytes and g writes 12; f hands it over through a small function of its own source. `row` is large enough."""
        text = """%struct.Pair = type { i32, i32 }
define void @f() {
  %1 = alloca %struct.Pair, align 4
  %2 = alloca [4 x i32], align 4
  call void @inside(ptr %1)
  %3 = getelementptr inbounds [4 x i32], ptr %2, i32 0, i32 1
  call void @func_00100100(ptr %3)
  %4 = getelementptr inbounds [4 x i32], ptr %2, i32 0, i32 2
  call void @func_00100100(ptr %4)
  ret void
}
define internal void @inside(ptr %0) {
  %2 = alloca ptr, align 4
  store ptr %0, ptr %2, align 4
  %3 = load ptr, ptr %2, align 4
  call void @func_00100100(ptr %3)
  ret void
}
declare void @func_00100100(ptr)
"""
        with tempfile.TemporaryDirectory() as folder:
            place = pathlib.Path(folder)
            (place / "ir" / "ab").mkdir(parents=True)
            (place / "data").mkdir()
            (place / "ir" / "ab" / "abcd.ll.z").write_bytes(zlib.compress(text.encode()))
            def modules(**absent):
                (place / "data" / "modules.json.z").write_bytes(zlib.compress(json.dumps(
                    {"sources": {"a.c": ["abcd", False]}, "names": {"f": "00100000"}, "absent": [], **absent}).encode()))
            modules()
            far = {START + 0x100: {0: 12}}
            found = [row for row in check_interfaces.variables(place, place, {"writes": far, "reads": {}}, 1)]
            read = [row for row in check_interfaces.variables(place, place, {"writes": {}, "reads": far}, 1)]
            modules(absent=["f"])  # in the source, and not in this version of the game
            self.assertEqual([row for row in check_interfaces.variables(place, place, {"writes": far, "reads": far}, 1)], [(None,) * 5 + (0,)])
        self.assertEqual([row[:5] for row in found[:-1]], [("variable", START, "f", "inside", "a0"), ("variable", START, "f", "func_00100100", "a0")])
        self.assertIn("has 8 bytes, inside writes 12", found[0][5])
        self.assertEqual(found[-1][5], 3)
        self.assertEqual([row[:5] for row in read[:-1]], [("beside", START, "f", "inside", "a0"), ("beside", START, "f", "func_00100100", "a0")])
        self.assertIn("has 8 bytes, inside reads 12", read[0][5])


@unittest.skipUnless(importlib.util.find_spec("rabbitizer"), "rabbitizer is not installed")
class PointerTest(unittest.TestCase):
    CALL = [lw(15, 0, A0), lw(V0, 8, 15), 0x00400000 | 0x09 | 31 << 11]  # lw $15, 0(a0); lw $2, 8($15); jalr $2

    def calls(self, *code, tables=()):
        return [(address - START, distance, r5900.spelled(new & 0xFFFFFFFF), r5900.spelled(old & 0xFFFFFFFF)[:2])
                for address, distance, new, old in r5900.pointer_calls([*code, *RETURN], START, tables)]

    def test_what_a_call_has_in_its_registers(self):
        self.assertEqual(self.calls(*self.CALL, move(A1, S0)), [(8, 8, ["a1"], ["a0", "a2"])])
        self.assertEqual(self.calls(*self.CALL, move(A1, 0)), [(8, 8, [], ["a0", "a2"])])          # nothing but a 0
        self.assertEqual(self.calls(li(A1, 5), call(START), 0, *self.CALL, 0), [(20, 8, [], [])])  # gone with the call before
        branch = [0x12000001, move(A1, S0)]                                                         # beqz s0, +1; move a1, s0
        self.assertEqual(self.calls(*branch, 0, *self.CALL, 0), [(20, 8, ["a1"], ["a0", "a2"])])
        self.assertEqual(self.calls(0x12000002, 0, li(A1, 5), *self.CALL, 0), [(20, 8, [], ["a0", "a2"])])  # only on one way

    def test_what_the_image_passes(self):
        """A call in a small function of the same source counts for the one that calls it."""
        module = ir.parse("""define i64 @f_00100000(i64 %0) {
  %2 = tail call i64 %9(i64 %0, i64 1, float 1.0)
  %3 = call i64 @inside(i64 %0)
  %4 = call i64 @f_00100100(i64 %0)
  %5 = call i64 @inside(i64 %4)
  ret i64 %2
}
define internal i64 @inside(i64 %0) {
  %2 = call i64 %8(i64 %0)
  ret i64 %2
}
define i64 @f_00100100(i64 %0) {
  %2 = call i64 %7(i64 %0, i64 2, i64 3)
  ret i64 %2
}
""")
        functions = {f.name: f for f in module.functions}
        self.assertEqual(check_pointers.passed(functions["f_00100000"], functions), [(2, 1), (1, 0), (1, 0)])

    def test_lines(self):
        a0, a1 = r5900.register_set("a0"), r5900.register_set("a1")
        there, tables = [(0x100000, 8, a0 | a1, 0), (0x100010, 12, a0, a1)], {8: {0x200000}, 12: {0x200100}}
        need = {0x200000: a0 | a1, 0x200100: a0}
        lines = check_pointers.lines_of(there, [(1, 0), (1, 0)], need, tables, a0)
        self.assertEqual([register for register, _ in lines], ["a1"])
        self.assertIn("1 calls there, 0 here: 00100000 (+8)", lines[0][1])
        self.assertEqual(check_pointers.lines_of(there, [(2, 0), (1, 0)], need, tables, a0), [])
        self.assertEqual(check_pointers.lines_of(there, [(1, 0), (1, 0)], {**need, 0x200000: a0}, tables, a0), [])  # nobody there wants it
        again = [*there, (0x100020, 8, a0, 0)]  # the same place of the table, and a1 holds nothing
        self.assertEqual(check_pointers.lines_of(again, [(1, 0)] * 3, need, tables, a0), [])


class KnownTest(unittest.TestCase):
    def test_every_line_has_a_reason(self):
        for line in check_interfaces.KNOWN.read_text(encoding="utf-8").splitlines():
            if line and line[0] != "#":
                match = check_interfaces.FINDING.match(line)
                self.assertTrue(match, line)
                self.assertGreater(len(line[match.end():].split()), 2, line)


if __name__ == "__main__":
    unittest.main()
