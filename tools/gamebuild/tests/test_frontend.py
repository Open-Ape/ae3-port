"""frontend.py: the second looks at a source. The tests with a compiler run only where clang is."""
import pathlib
import shutil
import tempfile
import unittest

from gamebuild import frontend, sources, toolchain

FOUND = toolchain.WINDOWS_FOLDER.is_dir() or shutil.which("clang")


class LayoutTest(unittest.TestCase):
    TEXT = """struct Plain { int a; bool b; };
struct Derived : Plain { bool c; };
extern "C" int f(Derived *d) { return d->c; }
"""

    def ir(self, text):
        with tempfile.TemporaryDirectory() as folder:
            result, errors, used = frontend.to_ir(sources.Source("src/a.cpp", "cpp", ()), text, (), pathlib.Path(folder))
        self.assertEqual(errors, [])
        return result, used

    def test_what_clang_says(self):
        text = """
*** Dumping AST Record Layout
         0 | struct Plain
         0 |   struct __ee_open<struct Plain> (base) (empty)
         0 |   int a
         4 |   union Plain::(anonymous at a.cpp:31:14) b
           | [sizeof=8, dsize=5, align=4,
           |  nvsize=5, nvalign=4]
"""
        self.assertEqual(frontend.layouts(text), {"struct Plain": ("8", [("0", "  ", "int a"), ("4", "  ", "union Plain::(anonymous) b")])})

    @unittest.skipUnless(FOUND, "clang is not installed")
    def test_gap_at_the_end_of_a_base(self):
        """The old compiler puts c into the gap behind b, at 5. For clang a plain structure ends with its gap."""
        text, used = self.ir(self.TEXT)
        self.assertIn("open_bases", used)
        self.assertNotIn("Dumping", text)
        self.assertRegex(text, r"%struct\.Derived = type <?\{ %struct\.Plain\.base, i8, \[2 x i8\] \}")
        _, used = self.ir(self.TEXT.replace("bool b;", "int b;"))  # no gap: nothing changes
        self.assertNotIn("open_bases", used)

    @unittest.skipUnless(FOUND, "clang is not installed")
    def test_a_base_that_cannot_be_changed(self):
        _, used = self.ir(self.TEXT + "Plain p = { 1, true };\n")
        self.assertIn("open_bases_not_possible", used)


if __name__ == "__main__":
    unittest.main()
