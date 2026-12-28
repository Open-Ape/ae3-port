"""The finished kit, as makers get it: copied into a folder with blanks and an umlaut, and used only by its own commands. Neither a disc nor the port nor the game is
needed for that. What the kit does with them has its tests in the other files of this folder.

build.py makes the kit, as build/ae3-modkit, and AE3_MODKIT names one that lies elsewhere. Without a kit these tests are skipped.
"""
import ast
import contextlib
import io
import json
import lzma
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from unittest import mock

from gamebuild import kit_facts
from modkit import commands, kit, port

from .made_up import CLANG

ROOT = pathlib.Path(__file__).resolve().parents[3]
FINISHED = pathlib.Path(os.environ.get("AE3_MODKIT") or ROOT / "build/ae3-modkit")
IN_THE_ZIP = ("README.md", "FORMATS.md", "LICENSE.txt", "examples", "modkit")
PAGES = ("README.md", "FORMATS.md", "examples/README.md")

# Header files that C++ cannot read, or that are for the console alone. A mod needs C or the exact form for them.
ONLY_IN_C = {"record_state.h"}
ONLY_EXACT = {"cinema_state.h": ".cpp", "m2c_ee_packed.h": ".cpp", "random_range.h": ".cpp", "screen_layout.h": ".cpp", "scene_cleanup.h": ".c"}
FUNCTIONS = 24  # so many are looked up and gone around, spread over the whole game

LINK = re.compile(r"\]\(([^)\s#]*)(#[^)\s]+)?\)")
BLOCK = re.compile(r"(?ms)^```(\w+)\n(.*?)^```$")
COMMAND = re.compile(r"^ *(python modkit.*?)$|`(python modkit[^`]*)`", re.M)
OF_THE_RELEASE = re.compile(r"https://github\.com/Open-Ape/ae3-port/blob/v([^/]+)/(.+)")


def anchors(text):
    """The names that GitHub gives to the headings of a page."""
    return {"#" + re.sub(r"[^\w\- ]", "", heading.lower()).replace(" ", "-") for heading in re.findall(r"(?m)^#+ (.+)$", re.sub(r"(?ms)^```.*?^```$", "", text))}


@unittest.skipUnless((FINISHED / "modkit/facts").is_dir(), "there is no finished kit: build.py makes one")
class FinishedKit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.top = pathlib.Path(cls.enterClassContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True))) / "mein Ordner für Mods" / "ae3-modkit"
        cls.top.mkdir(parents=True)
        for name in IN_THE_ZIP:
            place = FINISHED / name
            if place.is_dir():
                shutil.copytree(place, cls.top / name, ignore=shutil.ignore_patterns("cache", "__pycache__"))
            else:
                shutil.copy(place, cls.top / name)

    def run_kit(self, *words):
        """(what a command prints, its exit code), in a process of its own."""
        done = subprocess.run([sys.executable, "modkit", *map(str, words)], cwd=self.top, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              env={**os.environ, "OPEN_APE_HOME": str(self.top / "no launcher"), "PYTHONUTF8": "1"}, encoding="utf-8")
        return done.stdout.strip(), done.returncode

    def make_mod(self, id_, sources):
        """A mod in mods\\ with these files in source\\."""
        folder = self.top / "mods" / id_
        (folder / "source").mkdir(parents=True)
        (folder / "mod.json").write_text(json.dumps({"format": 1, "id": id_, "name": id_, "version": "1.0.0", "game": "ape-escape-3"}), encoding="utf-8")
        for name, text in sources.items():
            (folder / "source" / name).write_text(text, encoding="utf-8")
        return folder

    def builds(self, id_, sources=None):
        """Builds a mod, which has to work, and returns its needs.json."""
        folder = self.make_mod(id_, sources) if sources else self.top / "mods" / id_
        printed, code = self.run_kit("build", id_)
        self.assertEqual(code, 0, printed)
        return json.loads(next((folder / "code").rglob("needs.json")).read_text(encoding="utf-8"))

    # --- what is in it ----------------------------------------------------------------------------------------------

    def test_facts(self):
        """They belong to the locked decompilation, and all three versions are there."""
        lock = json.loads((ROOT / "decomp.lock").read_text(encoding="utf-8"))
        for release in kit.RELEASES:
            known = kit_facts.read(self.top / "modkit/facts" / f"{release.name}.json.xz")
            self.assertEqual((known["version"], known["commit"]), (release.name, lock["commit"]))
        self.assertEqual((self.top / "modkit/version.txt").read_text(encoding="utf-8"), (ROOT / "version.txt").read_text(encoding="utf-8").strip() + "\n")
        self.assertIn(lock["commit"], (self.top / "modkit/decompilation/README.txt").read_text(encoding="utf-8"))

    def test_helper(self):
        """The mod that writes the mistakes of scripts into the log is built, for all three versions."""
        needs = json.loads((self.top / "modkit" / commands.SCRIPTS / "code/needs.json").read_text(encoding="utf-8"))
        self.assertEqual((needs["discs"], len(needs["forms"]) - len(needs["calls_only"])), (["us", "eu", "jp"], 2))

    def test_says_nothing_about_where_it_was_made(self):
        """No path of this PC, and nothing that a build has left behind."""
        paths = {str(path).lower() for path in (ROOT, pathlib.Path.home())}
        paths = {form.encode() for path in paths for form in (path, path.replace("\\", "/"), path.replace("\\", "\\\\"))}
        for path in sorted(FINISHED.rglob("*")):
            name = path.relative_to(FINISHED)
            if path.is_file() and name.parts[0] in IN_THE_ZIP and "cache" not in name.parts:
                self.assertNotIn(path.suffix, (".pyc", ".tmp", ".log", ".iso", ".elf"), name)
                data = path.read_bytes()
                data = (lzma.decompress(data) if path.suffix == ".xz" else data).lower()
                self.assertFalse([one for one in paths if one in data], name)

    def test_for_python_3_12(self):
        for path in sorted((self.top / "modkit").rglob("*.py")):
            ast.parse(path.read_text(encoding="utf-8"), str(path), feature_version=(3, 12))

    # --- its pages --------------------------------------------------------------------------------------------------

    def test_links(self):
        """Each one leads to a file of the kit or of the repository, and to a heading that is there."""
        version = (ROOT / "version.txt").read_text(encoding="utf-8").strip()
        for name in PAGES:
            for target, anchor in LINK.findall((self.top / name).read_text(encoding="utf-8")):
                of_the_release = OF_THE_RELEASE.fullmatch(target)
                if target.startswith("https://") and not of_the_release:
                    continue
                place = ROOT / of_the_release[2] if of_the_release else (self.top / name).parent / target if target else self.top / name
                with self.subTest(f"{name}: {target}{anchor}"):
                    self.assertTrue(place.exists())
                    self.assertTrue(of_the_release is None or of_the_release[1] == version)
                    if anchor:
                        self.assertIn(anchor, anchors(place.read_text(encoding="utf-8")))

    def test_commands_of_the_guide(self):
        """Every command on the pages is one that the kit has, with options that it knows."""
        taken = []
        commands_of = {name: (lambda its, options, name=name: taken.append(name)) for name in vars(commands) if name.startswith("do_")}
        texts = [(self.top / name).read_text(encoding="utf-8") for name in PAGES] + [path.read_text(encoding="utf-8") for path in (self.top / "examples").glob("*/README.txt")]
        lines = sorted({line or word for text in texts for line, word in COMMAND.findall(text)} - {"python modkit"})
        self.assertGreater(len(lines), 25)
        for line in lines:
            printed = io.StringIO()
            with self.subTest(line), mock.patch.multiple(commands, **commands_of), contextlib.redirect_stderr(printed):
                try:
                    commands.run(shlex.split(line.replace("\\", "\\\\"))[2:], "")
                except SystemExit:
                    self.fail(printed.getvalue())
        self.assertEqual({name.removeprefix("do_") for name in taken}, {name.removeprefix("do_") for name in commands_of})  # and the guide shows all of them

    def test_examples_of_the_guide(self):
        """What the guide quotes from the examples stands there word by word, and its own examples can be read."""
        def plain(suffix, text):
            return re.sub(r"\s+", " ", kit.plain_json(text) if suffix == ".json" else text).strip()
        here = [(path.suffix, plain(path.suffix, path.read_text(encoding="utf-8")))
                for top in ("examples", "modkit/file-example") for path in (self.top / top).rglob("*") if path.suffix in (".c", ".luc", ".json")]
        texts = BLOCK.findall((self.top / "README.md").read_text(encoding="utf-8"))
        self.assertGreater(len(texts), 5)
        quoted, settings, place = 0, set(), None
        for language, text in texts:
            suffix = {"c": ".c", "lua": ".luc", "json": ".json"}[language]
            with self.subTest(text[:60]):
                if any(plain(suffix, text).rstrip("] ") in whole for of, whole in here if of == suffix):  # the rest of a list may be missing
                    quoted += 1
                    continue
                if suffix == ".c" and '#include "world_info.h"' in text:  # the guide's example of a place from another disc
                    self.assertIsNotNone(place)
                    folder = self.make_mod(place["id"], {"place.c": text})
                    (folder / "mod.json").write_text(json.dumps(place), encoding="utf-8")
                    if CLANG:
                        self.builds(place["id"])
                    continue
                self.assertEqual(suffix, ".json")
                whole = json.loads(kit.plain_json(text))  # one that only the guide has
                if isinstance(whole, dict):
                    if "from_disc" in whole:
                        place = whole
                        self.assertEqual(place["from_disc"]["files"], ["stage/asia_c"])
                    else:
                        settings = {f"${setting['key']}" for setting in whole["settings"]}
                    self.assertLessEqual({"format", "id", "name", "version", "game", "changes"}, set(whole))
                else:
                    self.assertEqual({entry["is"] for entry in whole}, settings)
        self.assertGreaterEqual(quoted, 4)

    # --- its commands -----------------------------------------------------------------------------------------------

    def test_help(self):
        printed, code = self.run_kit()
        self.assertEqual(code, 0)
        words = re.findall(r"(?m)^    python modkit (\w+)", printed)
        self.assertEqual(words, ["new", "find", "build", "check", "try", "textures", "unpack", "zip"])
        for word in words:
            printed, code = self.run_kit(word, "--help")
            self.assertEqual((code, printed.split("\n")[0].startswith(f"usage: python modkit {word}")), (0, True), printed)

    def test_without_port_and_disc(self):
        """Nobody is there who could answer a question, so the kit says how to name them."""
        self.run_kit("new", "alone", "--kind", "picture")
        for words, sentence in ((("check", "alone"), f"The kit does not know where the port is. Name the folder of {port.PROGRAM} once: --port"),
                                (("unpack", "us"), "The kit does not know where the image of this disc is. Name it:"),
                                (("find", "9.81"), "To look for a number the kit needs the image of your disc. Name it once: --disc")):
            printed, code = self.run_kit(*words)
            self.assertEqual((code, printed.startswith(sentence)), (1, True), printed)

    @unittest.skipUnless(CLANG, "clang is not installed")
    def test_keep_lives(self):
        """Stage deaths and direct deductions by the thief use different functions on all three discs."""
        folder = self.top / "examples/cheats"
        self.builds(folder)
        discs = set()
        for path in (folder / "code").rglob("needs.json"):
            needs = json.loads(path.read_text(encoding="utf-8"))
            discs.update(needs["discs"])
            for key in ("0026FA1C", "00191860"):
                self.assertIn(key, needs["forms"], f"Cheats does not intercept {key}")
                self.assertNotIn(key, needs["calls_only"])
        self.assertEqual(discs, {"us", "eu", "jp"})

    @unittest.skipUnless(CLANG, "clang is not installed")
    def test_each_kind(self):
        """`new` makes a mod of each kind, and the one with program code can be built at once."""
        for kind in ("picture", "number", "file", "code"):
            printed, code = self.run_kit("new", f"my-{kind}", "--kind", kind)
            self.assertEqual(code, 0, printed)
            mod = kit.read_mod(self.top / "mods" / f"my-{kind}")
            self.assertEqual((mod.id, mod.version, bool(mod.sources())), (f"my-{kind}", "0.1.0", kind == "code"))
        needs = self.builds("my-code")
        self.assertEqual((needs["discs"], list(needs["forms"]), needs["calls_only"]), (["us", "eu", "jp"], ["0033FCE4"], []))

    @unittest.skipUnless(CLANG, "clang is not installed")
    def test_headers(self):
        """Every header file can stand below ae3_mod.h in the usual form, but for those that are named above."""
        folder = self.top / "modkit/decompilation/include"
        names = {path.relative_to(folder).as_posix(): f"h{number}" for number, path in enumerate(sorted(folder.rglob("*.h")))}
        self.assertGreater(len(names), 100)
        self.assertLessEqual(ONLY_IN_C | set(ONLY_EXACT), set(names))

        def sources(headers, first="", suffix=".cpp"):
            head = f'{first}#include "ae3_mod.h"\n'
            return {"moment.c": head + "AE3_ON(step, (void)) { }\n", **{names[name] + suffix: f'{head}#include "{name}"\n' for name in headers}}
        self.make_mod("headers", sources(names))
        refused = {name for name, file in names.items() if kit.shown(f"source/{file}.cpp") in self.run_kit_once("build", "headers")}
        self.assertEqual(refused, ONLY_IN_C | set(ONLY_EXACT))
        self.builds("headers-in-c", sources(ONLY_IN_C, suffix=".c"))
        exact = "#define AE3_EXACT\n"
        self.builds("headers-exact", {**sources([n for n, s in ONLY_EXACT.items() if s == ".cpp"], exact), **sources([n for n, s in ONLY_EXACT.items() if s == ".c"], exact, ".c")})

    def run_kit_once(self, *words, known={}):
        """The same as run_kit, but a command that was run before is not run again."""
        if words not in known:
            known[words] = self.run_kit(*words)[0]
        return known[words]

    @unittest.skipUnless(CLANG, "clang is not installed")
    def test_function_with_a_name_by_value(self):
        """The sound manager takes a 32-byte name by value. All three versions pass its address."""
        printed, code = self.run_kit("find", "func_0035B010")
        self.assertEqual(code, 0, printed)
        self.assertNotIn("AE3_EXACT", printed)
        self.assertIn("const void *name", printed)
        wrapper = printed.split("\nTo go around it")[1].split("\n", 1)[1]
        self.builds("bank", {"bank.c": '#include "ae3_mod.h"\n' + wrapper + "\n"})

    @unittest.skipUnless(CLANG, "clang is not installed")
    def test_what_find_proposes(self):
        """`find` shows how to go around a function, and `build` takes just that."""
        functions = sorted(kit_facts.read(self.top / "modkit/facts/SCUS_975.01.json.xz")["functions"])
        chosen = functions[len(functions) // (2 * FUNCTIONS)::len(functions) // FUNCTIONS]
        with ThreadPoolExecutor(6) as pool:
            answers = list(pool.map(lambda key: self.run_kit("find", f"func_{key}"), chosen))
        usual, exact = [], []
        for key, (printed, code) in zip(chosen, answers):
            self.assertEqual(code, 0, printed)
            about, _, lines = printed.partition("\nTo go around it")
            self.assertIn("American " + key, about)
            if lines:
                (exact if "AE3_EXACT" in about else usual).append("\n".join(line.strip() for line in lines.split("\n")[1:]))
        self.assertGreater(len(usual), FUNCTIONS // 2)
        sources = {"usual.cpp": usual, **({"exact.cpp": exact} if exact else {})}
        # each in a namespace of its own source: two header files can say something else about the same thing, and nobody takes them together
        needs = self.builds("proposed", {f"{number}-{name}": ("#define AE3_EXACT\n" if name == "exact.cpp" else "") + '#include "ae3_mod.h"\n' + text + "\n"
                                         for name, texts in sources.items() for number, text in enumerate(texts)})
        self.assertGreaterEqual(len(needs["forms"]), len(usual))


if __name__ == "__main__":
    unittest.main()
