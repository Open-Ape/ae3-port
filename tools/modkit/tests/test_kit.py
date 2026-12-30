"""What the kit knows about itself, about its maker and about a mod.json, and whether it agrees with the rest of the port."""
import errno
import io
import os
import re
import runpy
import sys
import tempfile
import unittest
from pathlib import Path, PureWindowsPath
from unittest import mock

from gamebuild import agree, frontend
from modkit import commands, kit, making, packing, usual
from modkit.kit import Kit, Trouble

from .made_up import Case

ROOT = frontend.REPOSITORY


class Texts(unittest.TestCase):
    def read(self, text):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "mod.json"
            path.write_bytes(text if isinstance(text, bytes) else text.encode("utf-8"))
            return kit.read_json(path, "mod.json")

    def test_liberties(self):
        """Comments, commas behind the last entry and the mark at the start, as FORMATS.md allows them."""
        self.assertEqual(self.read('\ufeff{ // a comment, with "quotation marks"\n "a": [1, 2, /* and\n two lines */ ], "b": "// no comment, ]", }'), {"a": [1, 2], "b": "// no comment, ]"})
        self.assertEqual(self.read('{"a": "\\"/*", "b": "*/"} // the end'), {"a": '"/*', "b": "*/"})
        # A bracket in a comment closes nothing, and a line that somebody has switched off is one
        self.assertEqual(self.read('{\n "a": 1, // as in [1]\n // "b": {"c": 2},\n "d": 3, /* one */ "e": 4, /* } */ /* two */\n}'), {"a": 1, "d": 3, "e": 4})
        self.assertEqual(self.read("[1," + " /* a word */" * 50 + " 2]"), [1, 2])  # and many of them take no time

    def test_mistakes(self):
        for text, words in (('{\n "a": 1\n "b": 2\n}', "mod.json, line 3: Here something is wrong. Mostly a comma is missing at the end of the line before, or a bracket."),
                            ('{\n "a": 1,\n b: 2\n}', "mod.json, line 3: Here a name in quotation marks has to follow, or the bracket } has to come."),
                            ('{\n "a" 1\n}', "mod.json, line 2: Behind a name comes a colon."), ('{\n\n "a": yes\n}', "mod.json, line 3: Here a value has to follow. Texts need quotation marks."),
                            ('{\n "a": "b\n}', "mod.json, line 2: A text begins here and does not end in its line: the second quotation mark is missing."),
                            ('{"a": "C:\\Games"}', "mod.json, line 1: In a text \\ has to be written as \\\\."), ('{"a": 1}\n}', "mod.json, line 2: Here the file goes on although the last bracket is closed."),
                            ("", "mod.json, line 1: Here a value has to follow. Texts need quotation marks."), ('{"a": "1\t2"}', "mod.json, line 1: In a text a tab has to be written as \\t."),
                            ("[" * 100000, "mod.json has too many brackets inside of each other."),
                            ('{"version": ' + "1" * 5000 + "}", "mod.json has a number with thousands of digits."),
                            ('{\n "a": \u201cb\u201d\n}', 'mod.json, line 2: Only straight quotation marks count, the ones like this: ".'),
                            ('{\n \u201ea\u201c: 1\n}', 'mod.json, line 2: Only straight quotation marks count, the ones like this: ".'),
                            (b'{"a": "\xff"}', 'mod.json is not saved as UTF-8. The editor of Windows has that beside "Encoding", in the window of "Save as".')):
            with self.subTest(text[:40]), self.assertRaises(Trouble) as trouble:
                self.read(text)
            self.assertEqual(str(trouble.exception), words)

    def test_no_object(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaisesRegex(Trouble, r"^mod\.json cannot be read: \w.*\.$"):
                kit.read_json(Path(folder) / "mod.json", "mod.json")
            (Path(folder) / "mod.json").write_text("[1]", encoding="utf-8")
            with self.assertRaisesRegex(Trouble, "mod.json has to begin with { and end with }"):
                kit.read_mod(Path(folder))

    def test_what_is_in_the_way_of_a_file(self):
        full = OSError(errno.ENOSPC, "No space left on device")
        for problem, words in ((PermissionError(errno.EACCES, "no", "C:\\a.o"), "Windows does not let the kit use C:\\a.o. Is it open in another program? "),
                               (full, "There is no room left on the drive."), (OSError(errno.ENOSPC, "no", "C:\\a.o"), "There is no room left on the drive for C:\\a.o."),
                               (FileNotFoundError(errno.ENOENT, "Not there", "a.o"), "a.o: Not there."), (OSError("What is this"), "What is this.")):
            self.assertTrue(kit.about_a_file(problem).startswith(words), kit.about_a_file(problem))


    def test_in_one_step(self):
        """What is written on a full drive comes to nothing, and the old file is still whole."""
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "a.zip"
            for text in ("old", "new"):
                with kit.in_one_step(path) as part:
                    part.write_text(text, encoding="utf-8")
                with self.assertRaises(OSError), kit.in_one_step(path) as part:
                    part.write_text("half", encoding="utf-8")
                    raise OSError(errno.ENOSPC, "No space left on device")
                self.assertEqual([(there.name, there.read_text(encoding="utf-8")) for there in Path(folder).iterdir()], [("a.zip", text)])


class Start(unittest.TestCase):
    def test_a_mistake_of_the_kit(self):
        """The message for a public report contains neither the exception text nor the paths of the stack."""
        private = PureWindowsPath("Z:/other drive/private folder")
        problem = ValueError(f"{Path.home()} {str(private)!r} {private.as_posix()}")
        with mock.patch.object(commands, "run", side_effect=problem), mock.patch.object(sys, "path", list(sys.path)), \
                mock.patch.multiple(sys, stdout=io.TextIOWrapper(io.BytesIO()), stderr=io.TextIOWrapper(io.BytesIO())), self.assertRaises(SystemExit) as end:
            runpy.run_path(str(ROOT / "tools/modkit/__main__.py"), run_name="__main__")
        said = str(end.exception)
        self.assertIn("ValueError", said)
        self.assertIn("kit version from modkit/version.txt and the steps", said)
        self.assertIn("Review paths and personal details", said)
        for detail in ("Traceback", "private folder", str(Path.home()), str(ROOT)):
            self.assertNotIn(detail, said)


class Places(Case):
    def test_finds_a_mod(self):
        folder = self.make_mod("here", discs=["jp", "us", "moon"])
        for name in ("here", folder, str(folder) + os.sep, folder / "mod.json", os.path.join("here", "mod.json")):
            self.assertTrue(kit.find_mod(self.kit, name).folder.samefile(folder))
        mod = kit.find_mod(self.kit, "here")
        self.assertEqual((mod.id, mod.version, [release.short for release in mod.releases]), ("here", "1.0.0", ["us", "jp"]))
        with mock.patch.object(Path, "cwd", return_value=folder):
            self.assertEqual(kit.find_mod(self.kit, None).id, "here")
        self.assertEqual(kit.find_mod(self.kit, "arrow-cursor").folder, (self.kit.top / "examples/arrow-cursor").resolve())

    def test_finds_no_mod(self):
        """What it says then leads to the one that was meant."""
        def says(name, there=("my-picture", "my-number")):
            top = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
            for one in there:
                (top / "mods" / one).mkdir(parents=True)
                (top / "mods" / one / "mod.json").write_text("{}", encoding="utf-8")
            (top / "mods/saved").mkdir(parents=True)
            (top / "mods/saved/mod.json.txt").write_text("{}", encoding="utf-8")
            with mock.patch.object(Path, "cwd", return_value=top), self.assertRaises(Trouble) as trouble:
                kit.find_mod(Kit(top / "modkit"), name)
            return str(trouble.exception).replace(str(top), "TOP").replace("\\", "/")
        self.assertEqual(says(None), "Which mod? Its name belongs behind the command. In mods/ there are my-number and my-picture.")
        self.assertEqual(says(None, there=[f"mod-{number}" for number in range(12)]),
                         "Which mod? Its name belongs behind the command. In mods/ there are mod-0, mod-1, mod-10, mod-11, mod-2, mod-3, mod-4, mod-5 and 4 more.")
        self.assertEqual(says(None, there=[]), 'Which mod? There is none in mods/ yet, and "python modkit new my-mod" makes one.')
        for name in ("my-pictrue", "My_Picture", "my-picture-0.1.0.zip", os.path.join("mods", "mypicture")):
            self.assertEqual(says(name), f'There is no mod "{name}". Did you mean my-picture?'.replace("\\", "/"))
        self.assertEqual(says("weather"), 'There is no mod "weather" in TOP/mods. "python modkit new weather" makes one.')
        self.assertRegex(says(os.path.join("somewhere", "else")), "^.*/somewhere/else is no mod: it has no file mod.json.$")
        self.assertEqual(says("saved"), "mod.json is called mod.json.txt in TOP/mods/saved, and the Explorer does not show the end of it. Switch on File name extensions "
                                        "there, in the menu View, and take .txt away.")

    def test_remembers(self):
        """In modkit.ini beside the guide, where somebody can read and change it."""
        self.kit.remember("port", Path("C:/Spiele/100% ü/ae3-port"))
        self.kit.remember("disc us", Path("D:/a.iso"))
        self.assertEqual(Kit(self.kit.folder).remembered("port"), Path("C:/Spiele/100% ü/ae3-port"))
        self.assertIsNone(self.kit.remembered("disc eu"))
        self.kit.notes.write_text(self.kit.notes.read_text(encoding="utf-8"), encoding="utf-8-sig")  # as some editors save it
        self.assertEqual(self.kit.remembered("disc us"), Path("D:/a.iso"))
        self.kit.notes.write_text("port = here\n", encoding="utf-8")
        with self.assertRaisesRegex(Trouble, "modkit.ini cannot be read. Correct it, or delete it"):
            self.kit.remembered("port")
        self.kit.notes.unlink()

    def test_the_source_is_not_the_kit(self):
        with self.assertRaisesRegex(Trouble, "This is the source of the kit"):
            Kit().version

    def test_nobody_may_write_there(self):
        """Then the things that can be made again lie where Windows has such things."""
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(kit.tempfile, "gettempdir", return_value=folder):
            real = Path.mkdir

            def refuse(path, *arguments, **more):
                if path.name == "cache":
                    raise PermissionError(13, "no")
                real(path, *arguments, **more)
            with mock.patch.object(Path, "mkdir", refuse):
                self.assertEqual(Kit(self.kit.folder).cache, Path(folder) / "ae3-modkit-9.8.7")


class TheRestOfThePort(unittest.TestCase):
    def test_flags_of_the_compiler(self):
        """The objects for the tests of the runtime are made as the kit makes them."""
        text = (ROOT / "runtime/CMakeLists.txt").read_text(encoding="utf-8")
        for_cpp = re.search(r"set\(own_options (-[^)]*)\)", text)[1].split()
        command = text[text.index("COMMAND ${CMAKE_C_COMPILER} --target=x86_64-pc-linux-gnux32"):]
        flags = command[:command.index("-Wall")].replace("${own_options}", "").split()[2:]
        self.assertEqual(flags, usual.TARGET)
        self.assertEqual(for_cpp, usual.LANGUAGE[".cpp"][2:])

    def test_functions_that_are_closed(self):
        """The list for people has a name behind each address."""
        lines = [line for line in (ROOT / "tools/modkit/closed.txt").read_text(encoding="utf-8").splitlines() if line[:1] != "#"]
        self.assertGreater(len(lines), 100)
        for line in lines:
            self.assertRegex(line, r"^00[0-9A-F]{6} \w+$")
        self.assertEqual(lines, sorted(set(lines)))
        for disc in ("us", "eu", "jp"):
            self.assertEqual(0x0024B840 in agree.closed(ROOT / "tools/modkit/closed.txt", disc), disc == "eu")

    def test_programs_that_nobody_shares(self):
        """docs/mods/FORMATS.md has the list of files that a mod for others may not have. The kit has the same one."""
        text = (ROOT / "docs/mods/FORMATS.md").read_text(encoding="utf-8")
        rows = re.findall(r"(?m)^\| ((?:`\.[a-z0-9-]+` ?)+) \| (.*) \|$", text[text.index("**To give a mod to others**"):text.index("**Limits.**")])
        self.assertEqual({where: tuple(re.findall(r"\.[a-z0-9-]+", kinds)) for kinds, where in rows}, {"nowhere": packing.PROGRAMS, "only in `source\\`": packing.SCRIPTS})
        for kind in (*packing.PROGRAMS, *packing.SCRIPTS):
            self.assertTrue(packing.is_for_windows(f"data/some{kind.upper()}"), kind)
            self.assertEqual(packing.is_for_windows(f"Source/deep/some{kind}"), kind in packing.PROGRAMS, kind)
        self.assertFalse(packing.is_for_windows("source/some.js.txt") or packing.is_for_windows("data/exe") or packing.is_for_windows("source.c"))

    def test_examples(self):
        """The mods that `new` begins with are there, and each says what the maker has to write himself."""
        for kind, (_, place) in making.KINDS.items():
            folder = ROOT / ("mods" if place.startswith("examples/") else "tools") / place.removeprefix("examples/")
            text = (folder / "mod.json").read_text(encoding="utf-8")
            for key in ("id", "name", "version", "author", "about"):
                self.assertRegex(text, rf'(?m)^  "{key}": "[^"\n]+"', kind)


if __name__ == "__main__":
    unittest.main()
