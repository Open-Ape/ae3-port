"""Names and addresses, the facts of the whole program, sources, corrections, and the missing pieces."""
import gzip
import importlib.util
import json
import pathlib
import re
import struct
import tempfile
import unittest

from gamebuild import build, check_code, check_interfaces, data_map, facts, fixes, ir, link, mangling, passes, report, sources, versions
from gamebuild.symbols import Symbols
from gamebuild.versions import Version


def module(functions=(), variables=(), uses=(), uses_data=(), equations=()):
    return {"functions": [([*f, "mark"] if len(f) == 3 else [*f]) + [None] for f in functions], "variables": [list(v) for v in variables], "uses": list(uses),
            "uses_data": list(uses_data), "equations": [list(e) for e in equations]}


class SymbolTest(unittest.TestCase):
    def test_addresses(self):
        symbols = Symbols({"memcpy": 0x420000}, {})
        for name, address in {"func_00100000": 0x100000, "D_006C6D70+0x20": 0x6C6D90, "D_00100000 + 4": 0x100004, "D_0": 0,
                              "_ZTV10C_006B1298": 0x6B1298, "memcpy": 0x420000, "func_00100000_b": None, "vz": None}.items():
            self.assertEqual(symbols.address(name), address, name)

    def test_config_files(self):
        with tempfile.TemporaryDirectory() as folder:
            config = pathlib.Path(folder) / "config"
            config.mkdir()
            (config / "symbol_addrs.txt").write_text("// names\nentry = 0x00100134; // ELF entry point\nfree = 0x00100200; // type:func\n")
            (config / "cpp_symbols.txt").write_text("free = 0x00999999;\n_ZN1AD1Ev = 0x00100300; // type:func\n")
            (config / "more.txt").write_text("vz = 0x00630000; // type:data\n")
            symbols = Symbols.load(folder, config / "more.txt")
        self.assertEqual(symbols.addresses, {"entry": 0x100134, "free": 0x100200, "_ZN1AD1Ev": 0x100300,
                                             "vz": 0x630000})
        self.assertEqual(symbols.kinds["free"], "func")


class VersionTest(unittest.TestCase):
    MAP = """# a comment
gp 0x00734470
text 0x00100000 +0x0
text 0x0012250C none
text 0x00122F58 +0x120
data 0x00628260 +0x350
data 0x0062BBF0 +0x440
"""
    NAMES = """func_0012250C = 0x0012250C; // type:func
_ZN1AD1Ev = 0x001232A0; // type:func
D_006E3850 = 0x006E3BF0; // type:data
D_PAL_006F7860 = 0x006F7860; // type:data
"""

    def setUp(self):
        with tempfile.TemporaryDirectory() as folder:
            config = pathlib.Path(folder) / "config"
            config.mkdir()
            (config / "symbol_addrs.txt").write_text("main = 0x001037E0; // type:func\nadd = 0x00123000; // type:func\nlost = 0x00122600; // type:func\n")
            (config / "cpp_symbols.txt").write_text("_ZN1AD1Ev = 0x00123100; // type:func\n_ZN1AD2Ev = 0x00123100; // type:func\n_ZN1BD1Ev = 0x00122700; // type:func\n")
            (config / "more.txt").write_text("")
            (config / "SCES_536.42.map.txt").write_text(self.MAP)
            (config / "SCES_536.42.symbol_addrs.txt").write_text(self.NAMES)
            self.version = Version.load(folder, "SCES_536.42")
            self.symbols = Symbols.load(folder, config / "more.txt", self.version)

    def test_names(self):
        for name, address in {
                "main": 0x1037E0, "add": 0x123120, "lost": None,  # a function that differs, without a line of its own
                "func_0012250C": 0x12250C, "func_00123000": 0x123120, "D_0062BBF0": 0x62C030, "D_0062BBF0+0x20": 0x62C050,
                "_ZN1AD1Ev": 0x1232A0, "_ZN1AD2Ev": 0x1232A0, "func_00123100": 0x1232A0,  # all names of a place move together
                "D_006E3850 + 4": 0x6E3BF4, "D_PAL_006F7860": 0x6F7860, "D_PAL_006F7860+0x10": 0x6F7870, "D_JP_006F7860": None,
                "_ZTV10C_00630000": 0x630440, "unknown": None}.items():
            self.assertEqual(self.symbols.address(name), address, name)

    def test_what_people_write_stays_american(self):
        self.assertEqual(self.symbols.plain_name(0x123000), "add")
        self.assertEqual(self.symbols.american_address("add"), 0x123000)
        self.assertEqual(self.symbols.addresses["add"], 0x123120)
        self.assertNotIn("lost", self.symbols.addresses)

    def test_functions_that_are_not_there(self):
        """The deleting form of a destructor stands in no table; it is there when the others are."""
        program = facts.Program({"a.cpp": module([[name, "strong", "void ()"] for name in ("add", "lost", "helper", "_ZN1BD0Ev")])}, self.symbols)
        absent = [name for name in ("add", "lost", "helper", "_ZN1AD0Ev", "_ZN1AD1Ev", "_ZN1BD0Ev", "_ZN1BD1Ev", "_ZN1BD2Ev") if program.absent(name, "a.cpp")]
        self.assertEqual(absent, ["lost", "_ZN1BD0Ev", "_ZN1BD1Ev", "_ZN1BD2Ev"])

    def test_functions_that_are_not_there_go_first(self):
        """What such a function calls and which instructions it has is no part of this game. One that is there and calls it lacks a piece."""
        module = ir.parse("""define void @lost() {
  call void @add()
  call void asm "nop", ""()
  ret void
}
define void @add() {
  call void @lost()
  ret void
}
""")
        for symbols, defined, wanted in ((self.symbols, "@f_00123120()", "@lost()"),
                                         (Symbols({"add": 0x123000, "lost": 0x122600}, {}), "@f_00123000()", "@c_00122600()")):
            program = facts.Program({"a.c": facts.collect(ir.parse(str(module)))}, symbols)
            context = passes.Context("a.c", program, True)
            text = passes.run(ir.parse(str(module)), context)
            self.assertRegex(text, rf"(?m)^define .*{re.escape(defined)}")
            self.assertIn(wanted, text)
            is_there = symbols is not self.symbols
            self.assertEqual("@f_00122600()" in text, is_there)
            self.assertEqual((len(context.asm), context.counts["direct"], sorted(context.uses)), (1, 2, ["add", "lost"]) if is_there else (0, 1, ["add"]))

    def test_known_places_move_too(self):
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / "known.txt"
            path.write_text("argument 00123100 a1 a reason\nresult 00122600 v0 not in this version\n", encoding="utf-8")
            self.assertEqual(check_interfaces.load_known(self.version, path), {("argument", "001232A0", "a1")})
            self.assertEqual(len(check_interfaces.load_known(Version(), path)), 2)

    def test_areas_of_the_game(self):
        """tools/coverage has the American addresses of the original files, and coverage files of any version."""
        path = pathlib.Path(__file__).resolve().parents[2] / "coverage" / "coverage.py"
        described = importlib.util.spec_from_file_location("ae3_coverage", path)
        coverage = importlib.util.module_from_spec(described)
        described.loader.exec_module(coverage)
        here = Version.of_image({"version": self.version.name, "places": self.version.table()})
        self.assertEqual(coverage.american(here, [0x100010, 0x12250C, 0x122510, 0x123120, 0x1232A0]),
                         {0x100010: 0x100010, 0x12250C: 0x12250C, 0x122510: 0x12250C, 0x123120: 0x123000, 0x1232A0: 0x123100})
        self.assertEqual(coverage.american(Version(), [0x123000]), {0x123000: 0x123000})

    def test_unknown_version(self):
        with self.assertRaises(SystemExit):
            Version.load("nowhere", "SLUS_123.45")
        self.assertTrue(Version.load("nowhere").is_base)  # the American version needs no tables

    def test_texts(self):
        text = "//@ 00123000 add; void (ptr); a0;\nvoid f_00123000(); PAIR(00123000, 00123100, 0x00123000) c_00100000"
        self.assertEqual(self.version.text_here(text), "//@ 00123120 add; void (ptr); a0;\nvoid f_00123120(); PAIR(00123120, 001232A0, 0x00123000) c_00100000")
        self.assertEqual(Version().text_here(text), text)
        with self.assertRaises(SystemExit):
            self.version.text_here("f_00122600")

    def test_image_knows_its_version(self):
        again = Version.of_image({"version": self.version.name, "places": self.version.table()})
        for address in (0x100000, 0x12250C, 0x122600, 0x123000, 0x123100, 0x62BBF0, 0x6E3850):
            self.assertEqual(again.here(address), self.version.here(address))
        self.assertEqual(Version.of_image({}).here(0x123000), 0x123000)

    def test_options_of_a_source(self):
        """Only what can see a switch is compiled again; the register gp has another value in each version."""
        files = {"save_names.h": ["VERSION_S"], "menu.h": ["save_names.h"], "math.h": [], "b.c": ["menu.h"]}
        texts = {"a.c": ("#include \"game/menu.h\"\nint a;", ("-DVERSION_SCES_53642",)), "b.c": ("#include <math.h>", ()),
                 "c.c": ("#if defined(VERSION_SCES_53642)\n#endif", ("-DVERSION_SCES_53642",)), "d.c": ('#include "b.c"', ("-DVERSION_SCES_53642",)),
                 "e.c": ('register void *gp asm("$gp");', ("-D__EE_GP=0x00734470",))}
        reach = {mark: sources.reaching(files, mark) for mark in (sources.SWITCH, sources.GLOBAL_POINTER)}
        for name, (text, flags) in texts.items():
            source = sources.Source("src/" + name, "c", ("-Dx",))
            self.assertEqual(sources.for_version(source, sources.marks(text), reach, self.version).flags, ("-Dx", *flags), name)
            self.assertEqual(sources.for_version(source, sources.marks(text), reach, Version()), source)


class FilesTest(unittest.TestCase):
    """What lies in game/ for the three versions."""
    GAME = pathlib.Path(__file__).resolve().parents[3] / "game"

    def test_data_maps(self):
        """One for each version, of the same commit, and nothing in them but addresses and hashes."""
        commit = json.loads((self.GAME.parent / "decomp.lock").read_text(encoding="utf-8"))["commit"]
        self.assertEqual(data_map.file_of(versions.BASE).name, "data-map.json.gz")
        self.assertEqual(sorted(path.name for path in self.GAME.glob("data-map*")), sorted(data_map.file_of(name).name for name in versions.NAMES))
        sizes = []
        for name in versions.NAMES:
            text = json.loads(gzip.decompress(data_map.file_of(name).read_bytes()))
            self.assertEqual((sorted(text), text["commit"]), (["commit", "sources"], commit), name)
            for first, items in text["sources"].items():
                self.assertRegex(first, r"^00[1-6][0-9A-F]{5}$")
                for key, address in items.items():
                    self.assertRegex(f"{key} {address}", r"^[0-9a-f]{12}(?:\.\d+)* 00[1-7][0-9A-F]{5}$")
            sizes.append(sum(map(len, text["sources"].values())))
        self.assertGreater(min(sizes), 0.95 * max(sizes))

    def test_corrections_of_the_helpers_can_move(self):
        """Version.text_here finds an address only where nothing but a line of its own, f_ or c_ stands around it."""
        far = Version("SCES_536.42", 0, [(0x100000, 0x100)], [(0x628260, 0x100)])
        for path in sorted((self.GAME / "fixes").iterdir()):
            if path.suffix in (".s", ".c", ".cpp"):
                before, after = (re.findall(r"\b(?:[fc]_)?(00[1-9A-F][0-9A-F]{5})\b", text) for text in (path.read_text(encoding="utf-8"),
                                                                                                      far.text_here(path.read_text(encoding="utf-8"))))
                self.assertEqual([int(a, 16) + 0x100 for a in before], [int(a, 16) for a in after], path.name)


class ProgramTest(unittest.TestCase):
    SYMBOLS = Symbols({"_ZN1A1fEl": 0x110000}, {})

    def test_owner(self):
        program = facts.Program({
            "a.cpp": module([["func_00100000", "copy", "void ()"], ["helper", "strong", "void ()"]]),
            "b.cpp": module([["func_00100000", "strong", "i32 ()"], ["vz", "strong", "void ()"]]),
            "c.cpp": module([["func_00100000", "strong", "alias void ()"], ["vz", "strong", "void ()"]])}, self.SYMBOLS)
        self.assertEqual(program.owner, {0x100000: ("b.cpp", "func_00100000")})
        self.assertEqual(program.type[0x100000], "i32 ()")
        self.assertEqual(program.several, {0x100000: ["b.cpp", "c.cpp"]})
        self.assertEqual(program.shared, {"helper"})
        self.assertEqual(program.clashes, {"vz": ["b.cpp", "c.cpp"]})

    def test_static_functions_with_the_same_name(self):
        symbols = Symbols({"lookup": 0x3DCE78, "entry": 0x100134}, {})
        program = facts.Program({
            "game.c": module([["func_00180000", "strong", "void ()"], ["lookup", "internal", "i32 ()", "short"]]),
            "near.c": module([["func_003DC000", "strong", "void ()"], ["entry", "internal", "void ()", "x"]]),
            "expat.c": module([["XML_Parse", "strong", "void ()"], ["func_003DCF00", "strong", "void ()"],
                               ["lookup", "internal", "ptr (ptr)", "long"]])}, symbols)
        self.assertEqual(program.owner[0x3DCE78], ("expat.c", "lookup"))
        self.assertIsNone(program.address("lookup", "game.c"))
        self.assertNotIn(0x100134, program.owner)

    def test_members_of_different_classes_with_the_same_name(self):
        symbols = Symbols({"_ZN1TD1Ev": 0x542118}, {})
        program = facts.Program({
            "a.cpp": module([["_ZN1TD1Ev", "copy", "void (ptr)", "other class"]]),
            "b.cpp": module([["_ZN1TD1Ev", "weak", "void (ptr)", "asked for by name"]]),
            "c.cpp": module([["_ZN1TD1Ev", "copy", "void (ptr)", "asked for by name"]]),
            "d.cpp": module(uses=["_ZN1TD1Ev"])}, symbols)
        self.assertEqual(program.owner[0x542118], ("b.cpp", "_ZN1TD1Ev"))
        self.assertIsNone(program.address("_ZN1TD1Ev", "a.cpp"))
        self.assertEqual(program.address("_ZN1TD1Ev", "c.cpp"), 0x542118)
        self.assertEqual(program.address("_ZN1TD1Ev", "d.cpp"), 0x542118)

    def test_constructors_with_the_same_name(self):
        """clang writes C1 as a call of C2. So C1 looks the same everywhere, and only C2 tells whether it is the same constructor."""
        def text(body, kind):
            return (f"define {kind} void @_ZN4NameC1EPKc(ptr %0, ptr %1) {{\n  call void @_ZN4NameC2EPKc(ptr %0, ptr %1)\n  ret void\n}}\n"
                    f"define {kind} void @_ZN4NameC2EPKc(ptr %0, ptr %1) {{\n  {body}\n  ret void\n}}\n")
        texts = {"name.cpp": text("store i32 1, ptr %0, align 4", ""), "same.cpp": text("store i32 1, ptr %0, align 4", "linkonce_odr"),
                 "other.cpp": text("store i32 2, ptr %0, align 4", "linkonce_odr")}
        program = facts.Program({name: facts.collect(ir.parse(t)) for name, t in texts.items()}, Symbols({"_ZN4NameC1EPKc": 0x35AB88}, {}))
        self.assertEqual(program.owner[0x35AB88], ("name.cpp", "_ZN4NameC1EPKc"))
        self.assertEqual(program.address("_ZN4NameC1EPKc", "same.cpp"), 0x35AB88)
        self.assertIsNone(program.address("_ZN4NameC1EPKc", "other.cpp"))

    def test_inline_functions_of_one_name_in_several_sources(self):
        """The original kept one of them, behind the other functions of its source: the nearest, not the first by name."""
        symbols = Symbols({"_ZN2ItC1ERKS_": 0x4C8C08}, {})
        program = facts.Program({
            "001E/a.cpp": module([["func_001E1070", "strong", "void ()"], ["_ZN2ItC1ERKS_", "copy", "void ()", "calls another"]]),
            "003F/b.cpp": module([["_ZN2ItC1ERKS_", "copy", "void ()", "no address in this source"]]),
            "004C/c.cpp": module([["func_004C8B90", "strong", "void ()"], ["_ZN2ItC1ERKS_", "copy", "void ()", "copies"]])}, symbols)
        self.assertEqual(program.owner[0x4C8C08], ("004C/c.cpp", "_ZN2ItC1ERKS_"))
        self.assertIsNone(program.address("_ZN2ItC1ERKS_", "001E/a.cpp"))

    def test_linkage(self):
        self.assertEqual([facts.linkage(p) for p in ("dso_local", "linkonce_odr dso_local", "weak_odr", "internal")],
                         ["strong", "copy", "weak", "internal"])

    def test_equation_holds_only_in_its_source(self):
        program = facts.Program({"a.cpp": module(equations=[["_ZTV1B", "D_00630010", -8], ["D_00630020", "_ZGVZ1fvE1x", 0]]),
                                 "b.cpp": module()}, self.SYMBOLS)
        self.assertEqual(program.address("_ZTV1B", "a.cpp"), 0x630008)
        self.assertEqual(program.address("_ZGVZ1fvE1x", "a.cpp"), 0x630020)
        self.assertIsNone(program.address("_ZTV1B", "b.cpp"))

    def test_view_changes_with_the_owner(self):
        one = module([["func_00100000", "weak", "void ()"]])
        alone = facts.Program({"b.c": one}, self.SYMBOLS)
        other = facts.Program({"b.c": one, "a.c": module([["func_00100000", "strong", "void ()"]])}, self.SYMBOLS)
        self.assertNotEqual(alone.view("b.c", one), other.view("b.c", one))


class ManglingTest(unittest.TestCase):
    def test_long_and_vectors(self):
        known = {"_ZN1A1fEl": 1, "_ZN1A1gEm": 2, "_ZN1AC1EU8__vectori": 3, "_ZN1AC2EU8__vectori": 4, "_ZN1A1hEi": 5}
        names = ["_ZN1A1fEx", "_ZN1A1gEDU64_", "_ZN1AC1EDv4_i", "_ZN1AC2EDv4_i", "_ZN1A1kEx"]
        self.assertEqual(mangling.match(names, known),
                         {"_ZN1A1fEx": 1, "_ZN1A1gEDU64_": 2, "_ZN1AC1EDv4_i": 3, "_ZN1AC2EDv4_i": 4})

    def test_static_functions(self):
        self.assertEqual(mangling.match(["_ZL4readPKhPx", "_ZL4skipv", "_ZL5otherv"], {"_Z4readPKhPl": 1, "_Z4skipv": 2}),
                         {"_ZL4readPKhPx": 1, "_ZL4skipv": 2})


class SourceTest(unittest.TestCase):
    def test_list(self):
        with tempfile.TemporaryDirectory() as folder:
            src = pathlib.Path(folder) / "src" / "lib"
            src.mkdir(parents=True)
            for name, text in {"b.c": "", "a.cpp": "", "part.c": "", "x.S": "", "local.h": "", "build.skip": "part.c\n",
                               "build.flags": "-O2 -G0 -DA=1 -I{include}/gcc -fno-schedule-insns\n"}.items():
                (src / name).write_text(text)
            old = pathlib.Path(folder) / "src" / "sdk"
            old.mkdir()
            (old / "a.c").write_text("")
            (old / "build.compiler").write_text("x2.96\n")
            listed, extras = sources.list_sources(folder)
        self.assertEqual([(s.name, s.language) for s in listed],
                         [("src/lib/a.cpp", "cpp"), ("src/lib/b.c", "c"), ("src/lib/x.S", "asm"), ("src/sdk/a.c", "c")])
        self.assertEqual([s.old for s in listed], [False, False, False, True])
        self.assertEqual(listed[0].flags, ("-DA=1", "-I{include}/gcc"))
        self.assertEqual(extras, {"src/lib": ("local.h", "part.c")})
        # vfiprintf.c is a line that includes vfprintf.c, which is a source as well. What includes only itself needs nothing.
        more = sources.with_included(extras, {listed[1]: ["a.cpp", "part.c"], listed[3]: ["a.c"]})
        self.assertEqual(more, {"src/lib": ("local.h", "part.c", "a.cpp")})
        self.assertEqual(sources.INCLUDED.findall('#include "vfprintf.c"\n # include "x.h"\n//#include "y.c"\n'), ["vfprintf.c"])


    def test_functions_that_a_text_defines(self):
        text = "static int add(int a) { if (a) { return f(a); } }\nThing :: ~Thing() : x(1) {}\nint g(void);\nvoid h() __attribute__((weak)) {}\n"
        text += 'void i(void) __attribute__((alias("h")));\nvoid j(void) __attribute__((noreturn));\nint k(a, b)\n    const char *a, *b;\n{\n}\n'
        text += 'void l() asm("func_00100000");\nvoid *o() __asm__ ( "func_00100200" );\nregister int m asm("a1");\n#define N(a) (O(a) \\\n  (a))\nint p(int a)\n{ /* q(1) { */ }\n'
        self.assertEqual(sources.defines(text), ["Thing::~Thing", "add", "func_00100000", "func_00100200", "h", "i", "k", "p"])


class FixTest(unittest.TestCase):
    TEXT = ("Head\n\n=== 00100000\nWhy it\nis needed.\n--- old\nint a = {00630000};\n--- new\nint b = {00100200}();\n--- old\nint c;\n--- new\n\n"
            "=== include/b.h\nx\n--- old\n1\n--- new\n2\n=== 00100300\ny\n--- old\nx = 7;\n--- new\nx = 8;\n")

    def blocks(self):
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / "sources.txt"
            path.write_text(self.TEXT)
            return fixes.load(path)

    def test_load_and_apply(self):
        self.assertEqual(self.blocks()[0], ("00100000", "Why it is needed.", [("int a = {00630000};", "int b = {00100200}();"), ("int c;", "")]))
        self.assertEqual(fixes.apply("int a; int c;", [("int a;", "int b;"), ("int c;", "")]), ("int b; ", []))
        self.assertEqual(len(fixes.apply("int a; int a;", [("int a;", "int b;"), ("int c;", "")])[1]), 2)

    def test_the_source_is_found_by_the_address(self):
        """The function 00100000 is a destructor with a name of its own here, 00100200 has one too. The third correction fits nowhere."""
        symbols = Symbols({"_ZN5ThingD1Ev": 0x100000, "count": 0x100200}, {})
        texts = {"src/thing.cpp": "Thing::~Thing() throw() { int a = D_00630000; int c; }", "src/other.cpp": "void count() { Thing(); }",
                 "include/b.h": "1", "src/changed.c": "void func_00100300(void) { return; }"}
        defined = {}
        for source, text in texts.items():
            for name in sources.defines(text):
                defined.setdefault(name, []).append(source)
        placed, problems = fixes.place(self.blocks(), defined, symbols, texts.get)
        self.assertEqual(placed, {"src/thing.cpp": (("int a = D_00630000;", "int b = count();"), ("int c;", "")), "include/b.h": (("1", "2"),)})
        self.assertEqual(len(problems), 1)
        self.assertIn("00100300 (func_00100300) is not used", problems[0])
        self.assertIn("src/changed.c: the text to replace occurs 0 times: 'x = 7;'", problems[0])
        _, problems = fixes.place(self.blocks(), {}, symbols, texts.get)
        self.assertEqual(problems[0], "game/fixes/sources.txt: no source defines 00100000 (func_00100000)")

    def test_the_real_file_reads(self):
        blocks = fixes.load()
        self.assertTrue(all(old != new for _, _, pairs in blocks for old, new in pairs))
        for where, _, pairs in blocks:  # nothing in it depends on a name of the game
            self.assertTrue(fixes.ADDRESS.fullmatch(where) or where.startswith("include/"), where)
            self.assertNotRegex(" ".join(old + new for old, new in pairs), r"\b(?:func|D)_[0-9A-F]{8}")


class HelperTest(unittest.TestCase):
    def test_no_double_goes_to_a_function_of_the_game(self):
        """Functions of the game take a double in an integer register, C++ functions in a vector register. So a declaration of
        c_X in the helpers must not name one."""
        text = (fixes.FOLDER / "ee_names.cpp").read_text(encoding="utf-8")
        declarations = re.findall(r'^(.*)__asm__\("c_[0-9A-F]{8}"\);', text, flags=re.M)
        self.assertGreater(len(declarations), 5)
        for line in declarations:
            self.assertNotIn("double", line)


class ReportTest(unittest.TestCase):
    def test_result_of_the_last_called_function(self):
        for signature, result in {"p>v+w": "v0", "p>v+q": "v0:128", "p>v+?": "left", "p>v+h": "left", "p>v": "", "p>w+?": "v0"}.items():
            self.assertEqual(report.interface(signature), (["a0"], result), signature)


class AssemblyTest(unittest.TestCase):
    def test_descriptions(self):
        """Every function of game/fixes/assembly.s and movies.cpp says how it is called."""
        source, movies = build.PC_VERSIONS
        found = link.pc_versions(source)
        self.assertEqual(found[0x0042B920], {"name": "setjmp", "type": "i32 (ptr)", "in": ["a0"], "out": "v0",
                                             "source": "game/fixes/assembly.s"})
        labels = {line[2:10] for line in source.read_text(encoding="utf-8").splitlines() if line.startswith("f_")}
        self.assertEqual(labels, {f"{address:08X}" for address in found})
        text, found = movies.read_text(encoding="utf-8"), link.pc_versions(movies)
        self.assertEqual({*re.findall(r"void f_([0-9A-F]{8})\(", text), *" ".join(re.findall(r"PAIR\(([0-9A-F]{8}, [0-9A-F]{8})", text)).replace(",", "").split()},
                         {f"{address:08X}" for address in found})
        self.assertEqual(found[0x004101C8]["in"], ["a0", "a1"])


class CheckTest(unittest.TestCase):
    def test_original_code(self):
        """lui t7, 0x6D; lwc1 f0, -8(t7); jal 00427330; j 00100100 (another function); a jump inside is no call."""
        words = [0x3C0F006D, 0xC5E0FFF8, 0x0C109CCC, 0x08040040, 0x08040000]
        calls, numbers = check_code.original_facts(dict(zip(range(0x100000, 0x100014, 4), words)), 0x100000, 0x100014,
                                                   {0x6CFFF8: 0x3F800000}.get)
        self.assertEqual(calls, {0x427330, 0x100100})
        self.assertEqual(numbers, {0x6D0000, 0x3F800000})

    def test_order_of_calls(self):
        """jal A; beqz over jal B; jal C; jal A. Behind the target of the branch a new piece begins."""
        words = [0x0C040100, 0, 0x11E00003, 0, 0x0C040200, 0, 0x0C040300, 0, 0x0C040100, 0]
        pieces = check_code.original_order(dict(zip(range(0x100000, 0x100028, 4), words)), 0x100000, 0x100028)
        self.assertEqual([p for p in pieces if p], [[0x100400], [0x100800], [0x100C00, 0x100400]])
        self.assertIsNone(check_code.other_order([[1, 2]], [[5, 1, 2]]))
        self.assertIsNone(check_code.other_order([[1, 2]], [[1], [2, 5]]))  # not in one piece here: nothing can be said
        self.assertEqual(check_code.other_order([[1, 2, 3]], [[2, 1, 3]]), ([1, 2, 3], [2, 1, 3]))

    def test_functions_that_only_call_themselves(self):
        """Two forms of a constructor at one address end in a jump to itself. A loop from the first line on is something else."""
        found = check_code.listing_facts("""
03000000 <f_00100000>:
 3000000:      	push	rbx
 3000001:      	jmp	0x3000000 <f_00100000>

03000010 <f_00100010>:
 3000010:      	inc	edi
 3000012:      	je	0x3000016 <f_00100010+0x6>
 3000014:      	jmp	0x3000010 <f_00100010>
 3000016:      	call	0x100000 <c_00100000>
 300001b:      	ret
""")
        self.assertEqual([found[0x3000000][3], found[0x3000010][3]], [True, False])
        self.assertIn(0x100000, found[0x3000010][1])

    def test_calls_through_functions_of_the_image(self):
        """A small function without a PS2 address counts as part of its caller, instructions of the PS2 do not."""
        image = {0x3000000: ["f_00100000", {0x3000100, 0x3000200, 0x100100}, set(), False],
                 0x3000100: ["_ZN1AC1Ev", {0x3000000, 0x100200}, set(), False], 0x3000200: ["ee_add_s", {0x100300}, set(), False]}
        self.assertEqual(check_code.reached(image, 0x3000000), {0x100100, 0x100200})


class LostNameTest(unittest.TestCase):
    def test_a_function_that_only_config_knows_is_named(self):
        """A class got a new name in the sources and not in config/: its function would be gone without a word."""
        symbols = Symbols({"_ZN1A3getEv": 0x00100000, "free": 0x00100100, "func_00100204": 0x00100204, "table": 0x00700000},
                          {"_ZN1A3getEv": "func", "free": "func", "func_00100204": "func", "table": "data"})
        self.assertEqual(build.without_source(symbols, {0x00100100, 0x00100200}),
                         ["config/ has the function _ZN1A3getEv at 00100000, and no source defines it"])
        self.assertEqual(build.without_source(symbols, {0x00100000, 0x00100100}), [])


class LinkTest(unittest.TestCase):
    def test_missing_piece_names_itself(self):
        text = link.missing_code(["f_00100000", "ee_asm_1"])
        self.assertIn('"ee_asm_1":\nmovl $gb_name_1, %edi\njmp runtime_missing', text)
        self.assertIn('gb_name_1:\n.asciz "ee_asm_1"', text)

    def test_other_names_give_the_same_hash(self):
        """Only what the loader places counts: the table of names behind it does not, a changed instruction or place does."""
        def of(code, address=0x03000000, names=b""):
            size = 84 + len(code)  # the header of the file belongs to what is loaded, as in the real image
            head = bytearray(52)
            struct.pack_into("<II", head, 28, 52, size + len(names))
            struct.pack_into("<HH", head, 42, 32, 1)
            return link.loaded(bytes(head) + struct.pack("<8I", 1, 0, address, address, size, size, 5, 16) + code + names)
        self.assertEqual(of(b"\x90\xc3", names=b"old"), of(b"\x90\xc3", names=b"another"))
        self.assertEqual(len({of(b"\x90\xc3"), of(b"\x90\xcc"), of(b"\x90\xc3", 0x03001000)}), 3)


class MemoryTest(unittest.TestCase):
    def test_results_are_remembered_and_errors_are_not(self):
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / "last.json.z"
            asked = []

            def work(positions):
                asked.append(positions)
                return [{"errors": ["x"]} if i == 1 else {"n": i} for i in positions]
            for _ in range(2):
                memory = build.Memory(path)
                self.assertEqual(memory.fill("ir", ["a", "b", "c"], work), [{"n": 0}, {"errors": ["x"]}, {"n": 2}])
                memory.save()
        self.assertEqual(asked, [[0, 1, 2], [1]])


if __name__ == "__main__":
    unittest.main()
