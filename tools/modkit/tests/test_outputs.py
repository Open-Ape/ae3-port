"""Output paths of the kit. These tests need no compiler, port or disc."""
import stat
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from modkit import building, kit


class Outputs(unittest.TestCase):
    def setUp(self):
        self.top = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.mod = self.top / "example"
        self.mod.mkdir()
        self.code = self.mod / "code"
        self.other = self.top / "elsewhere"
        self.other.mkdir()

    def write(self, apart=False, folder=None):
        results = {kit.RELEASES[0]: building.Result(objects={"main.o": b"new"})}
        return building.write(SimpleNamespace(version="1.2.3", interface=0), kit.Mod(folder or self.mod, {}), results, apart, 23)

    def link(self, path, target):
        try:
            path.symlink_to(target, target_is_directory=True)
        except PermissionError:
            self.skipTest("This account cannot make symbolic links.")
        except OSError as problem:
            if getattr(problem, "winerror", None) != 1314:
                raise
            self.skipTest("Windows needs permission to make symbolic links.")

    def test_selected_root_can_be_a_link(self):
        link = self.top / "chosen"
        self.link(link, self.mod)
        self.write(folder=link)
        self.assertEqual((self.code / "main.o").read_bytes(), b"new")

    def test_code_cannot_be_a_link(self):
        (self.other / "old.o").write_bytes(b"keep")
        self.link(self.code, self.other)
        with self.assertRaisesRegex(kit.Trouble, "link"):
            self.write()
        self.assertEqual({p.name: p.read_bytes() for p in self.other.iterdir()}, {"old.o": b"keep"})

    def test_unused_version_is_checked_before_any_write(self):
        self.code.mkdir()
        previous = self.code / "needs.json"
        previous.write_bytes(b"shared")
        unused = self.code / kit.RELEASES[-1].name
        unused.mkdir()
        (unused / "old.o").write_bytes(b"keep")
        real = Path.lstat

        def attributes(path):
            if path == unused:
                return SimpleNamespace(st_mode=stat.S_IFDIR, st_reparse_tag=0xA0000003)  # Windows junction
            return real(path)

        with mock.patch.object(Path, "lstat", attributes), mock.patch.object(building, "in_one_step") as start:
            with self.assertRaisesRegex(kit.Trouble, "link"):
                self.write()
            start.assert_not_called()
        self.assertEqual(previous.read_bytes(), b"shared")
        self.assertEqual((unused / "old.o").read_bytes(), b"keep")

    def test_ambiguous_old_output_stops_cleanup(self):
        self.code.mkdir()
        previous = self.code / "needs.json"
        previous.write_bytes(b"shared")
        other = self.other / "mine"
        other.write_bytes(b"keep")
        old = self.code / "old.o"
        old.hardlink_to(other)
        with self.assertRaises(kit.Trouble):
            self.write(apart=True)
        self.assertTrue(old.samefile(other))
        self.assertEqual(other.read_bytes(), b"keep")
        self.assertEqual(previous.read_bytes(), b"shared")
        self.assertFalse((self.code / kit.RELEASES[0].name).exists())

    def test_only_old_outputs_go(self):
        self.code.mkdir()
        unused = self.code / kit.RELEASES[-1].name
        unused.mkdir()
        (self.code / "notes.txt").write_bytes(b"mine")
        (self.code / "main.o.part").write_bytes(b"busy")
        self.write(apart=True)
        self.write()
        self.assertTrue(unused.is_dir())
        self.assertFalse((self.code / kit.RELEASES[0].name).exists())
        self.assertEqual((self.code / "main.o").read_bytes(), b"new")
        self.assertEqual((self.code / "notes.txt").read_bytes(), b"mine")
        self.assertEqual((self.code / "main.o.part").read_bytes(), b"busy")

    def test_two_writers_do_not_share_a_temporary_file(self):
        path = self.mod / "file"
        partial = self.mod / "file.part"
        partial.write_bytes(b"keep")
        with kit.in_one_step(path) as one:
            one.write_bytes(b"first")
            with self.assertRaises(OSError), kit.in_one_step(path) as two:
                self.assertNotEqual(one, two)
                two.write_bytes(b"second")
                raise OSError("full")
            self.assertFalse(two.exists())
        self.assertEqual(path.read_bytes(), b"first")
        self.assertEqual(partial.read_bytes(), b"keep")

    def test_another_file_has_taken_its_place(self):
        path = self.mod / "file"
        path.write_bytes(b"old")
        with self.assertRaises(kit.Trouble), kit.in_one_step(path) as part:
            part.rename(self.mod / "moved")
            part.write_bytes(b"other")
        self.assertEqual(part.read_bytes(), b"other")
        self.assertEqual(path.read_bytes(), b"old")


if __name__ == "__main__":
    unittest.main()
