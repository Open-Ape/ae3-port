"""What the build does for mods: the header ae3_mod.h in its exact form, what the kit gets to know about the sources, and the numbers inside of calculations."""
import gzip
import json
import pathlib
import shutil
import struct
import tempfile
import unittest

from gamebuild import constants, frontend, kit_facts, sources, toolchain

FOUND = toolchain.find("clang")
HEADERS = ("tools/modkit/include/ae3_mod.h", "runtime/tests/mods/common.h")
MOD = """#define AE3_EXACT
#include "ae3_mod.h"
AE3_WRAP(u8, func_00100138, (s32 a, f32 b)) { return AE3_NEXT(func_00100138)(a, b) + ae3_setting("more"); }
AE3_WRAP_IF_THERE(s32, func_00100130, (s32 a)) { return AE3_NEXT(func_00100130)(a); }
AE3_REPLACE(f32, func_00100028, (f32 a, f32 b)) { return a * b; }
AE3_ON(saved, (s32 slot)) { ae3_log("%d", slot); }
"""


class Header(unittest.TestCase):
    """tools/modkit/include/ae3_mod.h: both languages go through the options that the game is built with."""

    @unittest.skipUnless(FOUND, "clang is not installed")
    def test_exact_form(self):
        for language in ("c", "cpp"):
            with self.subTest(language), tempfile.TemporaryDirectory() as folder:
                stage = pathlib.Path(folder)
                (stage / "include").mkdir()
                for header in HEADERS:
                    shutil.copy(frontend.REPOSITORY / header, stage / "include")
                result, errors, _ = frontend.to_ir(sources.Source(f"src/a.{language}", language, ()), MOD, (), stage)
                self.assertEqual(errors, [])
                for name in ("func_00100138", "func_00100130", "func_00100028", "ae3_on_saved"):
                    self.assertRegex(result, rf"(?m)^define .*@{name}\(")
                for name in ("ae3_next_func_00100138", "ae3_next_func_00100130"):
                    self.assertRegex(result, rf"(?m)^@{name} = external .*global ptr")


class Facts(unittest.TestCase):
    """What kit_facts.py reads in the sources."""

    def test_variables(self):
        text = ('extern f32 speed;\nextern "C" {\nextern s32 a, *b, c[4];\n}\n  extern struct Entity *entities[2][3];\nextern const char *const names[];\n'
                "extern void call(s32 a);\nextern s32 value = 3;\nextern volatile u32\n  flags;\n")
        self.assertEqual(dict(kit_facts.declared_variables(text)), {"speed": "f32", "a": "s32", "b": "s32 *", "c": "s32[4]", "entities": "struct Entity *[2][3]",
                                                                    "names": "const char *const[]", "flags": "volatile u32"})

    def test_first_lines(self):
        """The one that went into the build, if a source has a function for each version. Its type tells which one that is."""
        text = """
#include "common.h"
static s32 one(s32 a, void (*b)(s32, s32))
{
    return two(3) + one(1, 0);
}
s32 two(s32 a);
#ifdef VERSION_SCES_53642
void two(s32 a, s32 b) {
}
#else
void
two(s32 a)
{ }
#endif
Vector three(f32 x) { }
void *four(void) { }
"""
        self.assertEqual(kit_facts.first_lines(text, {"one": "i32 (i32, ptr)", "two": "void (i32)", "three": "void (ptr, float)", "four": "ptr ()", "five": "void ()"}),
                         {"one": "s32 one(s32 a, void (*b)(s32, s32))", "two": "void two(s32 a)", "three": "Vector three(f32 x)", "four": "void *four(void)"})
        self.assertEqual(kit_facts.first_lines(text, {"two": "void (i32, i32)"}), {"two": "void two(s32 a, s32 b)"})

    def test_header_files(self):
        """A method is no function of C, also if it is called like one."""
        text = 'extern "C" {\nclass A {\n    void read(s32 a);\n    struct { s32 b; } c;\n};\nvoid write(s32 a);\n}\n#define X (3)\nextern s32 more(void);\n'
        plain = kit_facts.without_classes(text)
        found = {match[1]: kit_facts.head_at(plain, match.start(), match.end(2)) for match in kit_facts.PROTOTYPE.finditer(plain)}
        self.assertEqual(found, {"write": "void write(s32 a)", "more": "s32 more(void)"})

    def test_signatures_of_assembly(self):
        for places, signature in (((["a0", "f12"], ""), "wf>v"), ((["a0:64", "a1:128", "a2:unused"], "v0"), "lqW>w"), ((["a0", "..."], "f0"), "w.>f"), (([], "v0:64"), ">l")):
            self.assertEqual(kit_facts.signature_of(*places), signature)


# A few instructions of the PS2
def lui(to, high):
    return 15 << 26 | to << 16 | high


def addiu(to, of, low):
    return 9 << 26 | of << 21 | to << 16 | low & 0xFFFF


def lwc1(base, low):
    return 49 << 26 | base << 21 | low & 0xFFFF


def beq(a, b, far):
    return 4 << 26 | a << 21 | b << 16 | far & 0xFFFF


NOTHING, BACK, CALL = 0, 31 << 21 | 8, 3 << 26 | 0x00100000 >> 2


class Constants(unittest.TestCase):
    def test_loads(self):
        """From where a function loads its numbers, as far as every way through it leads to the same address."""
        for words, wanted in (([lui(2, 0x69), lwc1(2, 0x7770), BACK, NOTHING], {0x00697770}), ([lui(2, 0x6A), addiu(3, 2, -0x7F00), BACK, lwc1(3, 4)], {0x00698104}),
                              ([lwc1(28, -16), BACK, NOTHING], {0x006EFFF0}), ([lwc1(4, 0), BACK, NOTHING], set()),
                              ([lui(2, 0x69), CALL, NOTHING, lwc1(2, 0)], set()), ([lui(16, 0x69), CALL, NOTHING, lwc1(16, 0)], {0x00690000}),
                              ([lui(2, 0x69), beq(4, 0, 2), NOTHING, lui(2, 0x6A), lwc1(2, 0), BACK, NOTHING], set()),
                              ([lui(2, 0x69), beq(4, 0, 2), NOTHING, lui(3, 0x6A), lwc1(2, 0), BACK, NOTHING], {0x00690000})):
            self.assertEqual(constants.loads(words, 0x00200000, 0x006F0000), wanted)

    def test_readers(self):
        """Nobody has a copy of what the compiled game names itself."""
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / "constants.json.gz"
            path.write_bytes(gzip.compress(json.dumps({"numbers": {"00100000": ["00697770", "00697774"], "00100100": ["00697774"]}, "lists": {"00100200": [["006A0000", 8]]}}).encode()))
            known = constants.Constants(path)
        self.assertEqual(known.readers(b"nothing in it"), {0x00697770: [0x00100000], 0x00697774: [0x00100000, 0x00100100], 0x006A0000: [0x00100200], 0x006A0004: [0x00100200]})
        self.assertNotIn(0x00697770, known.readers(b"abc" + struct.pack("<I", 0x00697770) + b"d"))
        self.assertEqual(constants.Constants(None).readers(b""), {})
        self.assertEqual(constants.ranges([8, 0, 4, 20]), [(0, 12), (20, 24)])

    def test_the_files(self):
        """One for each version, with addresses in the memory of the game."""
        for version in ("SCUS_975.01", "SCES_536.42", "SCPS_150.96"):
            known = constants.Constants(constants.file_of(version))
            self.assertGreater(len(known.numbers), 1000)
            self.assertTrue(all(0x00100000 <= address < 0x02000000 and address % 4 == 0 for addresses in known.numbers.values() for address in addresses))


if __name__ == "__main__":
    unittest.main()
