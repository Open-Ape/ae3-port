"""Items of data: data.py and data_map.py."""
import gzip
import json
import pathlib
import struct
import tempfile
import unittest

from gamebuild import convention, data, data_map, ir, passes

TEXT = """%struct.Entry = type { i8, i32, ptr, ptr }
@.str = private unnamed_addr constant [4 x i8] c"on\\5C\\00", align 1
@.str.1 = private unnamed_addr constant [3 x i8] c"no\\00", align 1
@list = internal constant [2 x %struct.Entry] [%struct.Entry { i8 -1, i32 258, ptr @.str, ptr @func_00100100 }, %struct.Entry zeroinitializer], align 4
@end = internal constant ptr getelementptr inbounds nuw (i8, ptr @.str.1, i32 2), align 4
@inner = internal constant ptr getelementptr inbounds ([2 x %struct.Entry], ptr @list, i32 0, i32 1, i32 2), align 4
@number = internal constant <{ float, i16, <2 x i32> }> <{ float 1.500000e+00, i16 -2, <2 x i32> <i32 1, i32 2> }>, align 4
@pool = internal global [8 x i32] zeroinitializer, align 4
declare void @func_00100100()
"""


def items(text, address=lambda name: 0x00100100 if name == "func_00100100" else None):
    module = ir.parse(text)
    return data.Items(module, convention.Types(module), address)


class ContentTest(unittest.TestCase):
    def test_bytes(self):
        found = items(TEXT)
        self.assertEqual(bytes(found.content(".str").data), b"on\\\0")
        self.assertEqual(bytes(found.content("list").data), struct.pack("<b3xi8x", -1, 258) + bytes(16))
        self.assertEqual(found.content("list").pointers, {8: (".str", 0), 12: ("func_00100100", 0)})
        self.assertEqual(found.content("end").pointers, {0: (".str.1", 2)})
        self.assertEqual(found.content("inner").pointers, {0: ("list", 24)})
        self.assertEqual(bytes(found.content("number").data), struct.pack("<fhii", 1.5, -2, 1, 2))

    def test_unknown(self):
        """What has no fixed content has none here either, and is no reason to stop."""
        found = items("@a = internal global i32 sub (i32 ptrtoint (ptr @b to i32), i32 ptrtoint (ptr @c to i32)), align 4\n")
        self.assertIsNone(found.content("a"))
        self.assertTrue(found.key("a"))

    def test_keys(self):
        """The number of a string does not matter, its text does; and a table is another one if its texts are."""
        a, b = items(TEXT), items(TEXT.replace("@.str.1", "@.str.7"))
        self.assertEqual([a.key(n) for n in (".str", "list", "end")], [b.key(n) for n in (".str", "list", "end")])
        self.assertEqual(a.key(".str.1"), b.key(".str.7"))
        self.assertNotEqual(a.key(".str"), a.key(".str.1"))
        self.assertNotEqual(a.key("list"), items(TEXT.replace('c"on', 'c"in')).key("list"))

    def test_two_that_name_each_other(self):
        text = "@a = internal global { ptr, i32 } { ptr @b, i32 1 }, align 4\n@b = internal global { ptr, i32 } { ptr @a, i32 2 }, align 4\n"
        found, turned = items(text), items("\n".join(reversed(text.split("\n"))))
        self.assertNotEqual(found.key("a"), found.key("b"))
        self.assertEqual([found.key("a"), found.key("b")], [turned.key("a"), turned.key("b")])

    def test_names_do_not_matter(self):
        """Files, functions, classes and variables get better names from commit to commit; what lies in the game's data stays."""
        text = """@func_00100000.count = internal global i32 0, align 4
@func_00100000.last = internal global i32 0, align 4
@__PRETTY_FUNCTION__.func_00100000 = private unnamed_addr constant [21 x i8] c"void func_00100000()\\00", align 1
@_ZTS10C_006B1298 = linkonce_odr constant [13 x i8] c"10C_006B1298\\00", align 1
@_ZTI10C_006B1298 = linkonce_odr constant { ptr, ptr } { ptr @table, ptr @_ZTS10C_006B1298 }, align 4
@names = internal constant [2 x ptr] [ptr @func_00100000.count, ptr @_ZTI10C_006B1298], align 4
"""
        new = text.replace("func_00100000", "Thing_update").replace("10C_006B1298", "5Thing").replace("[13 x", "[7 x").replace("names", "kinds")
        old, new = items(text), items(new.replace("[21 x", "[20 x"))
        self.assertEqual([old.key(name) for name in old.variables], [new.key(name) for name in new.variables])
        self.assertEqual(len(set(old.keys.values())), 6)

    def test_one_more_of_the_same(self):
        """Two variables that hold the same are told apart by their order. If a third one comes, none of them is found any more."""
        text = "@a = internal global i32 0, align 4\n@b = internal global i32 0, align 4\n"
        old, new = items(text), items("@c = internal global i32 0, align 4\n" + text)
        self.assertEqual({key[12:] for key in old.keys.values() or [old.key("a"), old.key("b")]}, {".1.2", ".2.2"})
        self.assertFalse({old.key("a"), old.key("b")} & {new.key(name) for name in "abc"})


class Executable:
    """A piece of made-up game data at 0x00600000."""

    def __init__(self, contents):
        self.contents = contents

    def section_of(self, address):
        return {"name": ".text"} if address < 0x00600000 else {"name": ".rodata"} if self.bytes(address, 1) else None

    def bytes(self, address, size):
        start = address - 0x00600000
        return self.contents[start:start + size] if 0 <= start and start + size <= len(self.contents) else None

    def word(self, address):
        found = self.bytes(address, 4)
        return found and struct.unpack("<I", found)[0]


class Places:
    """What the original's object says: `list` lies at 0x00600008, and there are two texts that nobody names."""
    outside = {}

    def __init__(self, contents):
        self.retail, self.symbols = Executable(contents), {"list": [(1, 0, 32)]}

    def of_symbol(self, section, start, size):
        return 0x00600008

    def of_content(self, size, text, pointers):
        return {0x00600030} if text == b"no\0" else set()


class SearchTest(unittest.TestCase):
    def search(self, contents):
        found = data_map.Source(items(TEXT).describe(), Places(contents))
        found.search()
        return {name: address for name, address in found.address.items()}, found.refused

    def test_search(self):
        """By name, by content, and by following a pointer."""
        table = struct.pack("<b3xiII", -1, 258, 0x00600000, 0x00100100) + bytes(16)
        found, _ = self.search(b"on\\\0" + bytes(4) + table + bytes(8) + b"no\0" + bytes(5))
        self.assertEqual(found, {"list": 0x00600008, ".str": 0x00600000, ".str.1": 0x00600030})

    def test_other_content(self):
        """The name is right, but a number or a text is another one: no address."""
        for number, text in ((259, b"on\\\0"), (258, b"or\\\0")):
            table = struct.pack("<b3xiII", -1, number, 0x00600000, 0x00100100) + bytes(16)
            found, refused = self.search(text + bytes(4) + table + bytes(8) + b"no\0" + bytes(5))
            self.assertEqual(found, {".str.1": 0x00600030})
            self.assertIn("list", refused)


class MapTest(unittest.TestCase):
    def test_file(self):
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / "map.gz"
            path.write_bytes(gzip.compress(json.dumps({"commit": "c", "sources": {
                "00100000": {"0123": "00600030", "4567": "00600040"}, "00100200": {"0123": "00600050", "89AB": "00600060"}}}).encode()))
            found = data_map.DataMap(path)
        self.assertEqual(found.commit, "c")
        self.assertEqual(found.places([0x100000, 0x100100]), {"0123": 0x600030, "4567": 0x600040})
        self.assertEqual(found.places([0x100000, 0x100200]), {"4567": 0x600040, "89AB": 0x600060})  # two files that became one
        self.assertEqual(data_map.DataMap(None).places([0x100000]), {})

    def test_pass(self):
        """An item with an entry becomes an address of the game's memory, the others stay."""
        class Program:
            shared = ()

            def address(self, name, source):
                return None

        module = ir.parse(TEXT + "define internal ptr @f() {\n  ret ptr @.str.1\n}\n")
        context = passes.Context("a.c", Program(), False, places={items(TEXT).key(".str.1"): 0x00600030, "000000000000": 0x00600040})
        passes.data_in_place(module, context)
        module.functions = [f for f in module.functions if f.body is not None]
        passes.names(module, context)
        self.assertIn("ret ptr getelementptr (i8, ptr @ps2, i32 6291504)", str(module))
        self.assertNotIn("@.str.1 =", str(module))
        self.assertIn("@.str =", str(module))
        self.assertEqual((context.placed, context.lost), ({".str.1": 0x00600030}, [["000000000000", 0x00600040]]))


if __name__ == "__main__":
    unittest.main()
