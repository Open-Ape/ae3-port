"""How the kit finds the port and the discs, asks the port, and shows what the log of a start says. A small program in Python stands in for the port."""
import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from modkit import kit, port
from modkit.kit import Trouble

from . import made_up
from .made_up import Case

STAND_IN = r'''
import pathlib, sys, time
kind, options = sys.argv[1], sys.argv[2:]
said = {"good": '{"format": 1, "disc": "us", "compared": true}\r\n{"id": "a"}\r\n', "old": "", "silent": ""}
if kind in said:
    sys.stdout.buffer.write(said[kind].encode())
    sys.stderr.write("ae3-port: there is no option --check-mods\nmore about it\n" if kind == "old" else "")
    sys.exit(kind == "old")
log = pathlib.Path(options[options.index("--log") + 1])
code, end = {
    "ended": (0, " 13.00  The program has ended\r\n"),
    "fields": (3, " 13.00  The game has stopped: this is the field at which the run was to end.\r\n"),
    "seconds": (3, " 13.00  The game has stopped: it was stopped from outside, because its time was over.\r\n"),
    "stopped": (3, """ 13.00  The game has stopped. It reads 0x4 through a null pointer.\r\n  Function: goes_wrong (mod a) +0x6\r\n  Registers:\r\n    rax 0    rbx 1\r
  Functions on the stack, the last call first (a line can be left over from an earlier call):\r\n    00253904 func_00253904 +0x3F\r\n""" + 9 * "    001037E8 main +0x7B\r\n" + """\r
 13.00  Threads:\r\n  Thread 1\r\n 13.00  The game has stopped: it reads 0x4 through a null pointer. That was in the mod "A".\r\n"""),
}[kind]
with log.open("wb") as file:
    for part in (b"  0.00  ae3-port 9.8.7\r\n  0.01  Mods: two of thr", b"ee run\r\n  0.02  Mod a: \xc3\xa4 \xff\r\n", b"  1.00  The game: Mods are fine\r\n 12.50  Mod b is left out\n 12.60  Textures: 2 were written out\r\n",
                 end.encode()):
        file.write(part)
        file.flush()
        time.sleep(0.3)
sys.stderr.write("The report of a stop can be long.\n" * 1000)  # Windows has room for 4 KB of it in a pipe, and lets the program wait until somebody reads them
sys.exit(code)
'''


def said_by(function, *arguments):
    """(what a function returns, what it prints)"""
    with contextlib.redirect_stdout(io.StringIO()) as printed:
        return function(*arguments), printed.getvalue()


class Program(unittest.TestCase):
    """The port as a program that is started."""

    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True))) / "ein Ordner ü"
        self.folder.mkdir()
        (self.folder / "stand_in.py").write_text(STAND_IN, encoding="utf-8")

    def stand_in(self, kind):
        """A Port whose command line starts the program above, with a word for what it shall do."""
        self.enterContext(mock.patch.object(port.Port, "command", lambda its, disc, options: [sys.executable, str(self.folder / "stand_in.py"), str(kind), *map(str, options)]))
        return port.Port(self.folder / port.PROGRAM)

    def test_command_line(self):
        """What the maker writes behind -- counts before what the kit says by itself."""
        its = port.Port("C:/a port/ae3-port.exe")
        self.assertNotIn("--disc", its.command(None, ["--mod", "b"]))
        self.assertEqual(its.command("a.iso", ["--mod", "b"]), [str(its.program), "--disc", "a.iso", "--image", str(Path("C:/a port/image")), "--mod", "b"])
        self.assertEqual(its.command("a.iso", ["--image", "c", "--log", Path("--disc")]), [str(its.program), "--disc", "a.iso", "--image", "c", "--log", "--disc"])

    def test_says(self):
        self.assertEqual(self.stand_in("good").says("a.iso", []), '{"format": 1, "disc": "us", "compared": true}\n{"id": "a"}')
        for kind, words in (("old", "The port does not answer: ae3-port: there is no option --check-mods\nThis port is too old: mods begin with version 0.1.4."),
                            ("silent", "The port does not answer: without a reason")):
            with self.subTest(kind), self.assertRaises(Trouble) as trouble:
                self.stand_in(kind).says("a.iso", [])
            self.assertEqual(str(trouble.exception), words)
        with mock.patch.object(port.subprocess, "run", side_effect=subprocess.TimeoutExpired("x", 1)), self.assertRaisesRegex(Trouble, "has not answered for five minutes"):
            self.stand_in("good").says("a.iso", [])

    def test_no_program(self):
        its = port.Port(self.folder / port.PROGRAM)
        for start in (lambda: its.says("a.iso", []), lambda: port.start(its, "a.iso", self.folder / "try", [])):
            with self.assertRaisesRegex(Trouble, r"ae3-port\.exe cannot be started: "):
                start()

    def test_start(self):
        """The lines about mods come out while the program runs, whole ones only. A game that has stopped by itself has the same exit code as one that a test ends."""
        folder = self.folder / "try"
        why = "\n".join(["", 'The game has stopped: it reads 0x4 through a null pointer. That was in the mod "A".', "  Function: goes_wrong (mod a) +0x6",
                         "  Called by, the last one first:", "    00253904 func_00253904 +0x3F", *7 * ["    001037E8 main +0x7B"], ""])
        for kind, end in (("ended", ""), ("fields", ""), ("seconds", ""), ("stopped", why)):
            with self.subTest(kind):
                self.assertEqual(said_by(port.start, self.stand_in(kind), "a.iso", folder, ["--mod", "x"]),
                                 (not end, f"  Mods: two of three run\n  Mod a: ä \ufffd\n  Mod b is left out\n  Textures: 2 were written out\n{end}The whole log: {folder / port.LOG}\n"))

    def test_does_not_begin(self):
        """No disc, no image, a damaged settings file: the port says that and writes no log."""
        for said, words in ((b"There is no such disc.\r\n", "There is no such disc."), (b"", "The port has ended without a word.")):
            def begin(command, stderr, said=said, **_):
                stderr.write(said)
                return mock.Mock(poll=lambda: 1, returncode=1)
            with mock.patch.object(port.subprocess, "Popen", begin):
                self.assertEqual(said_by(port.start, port.Port(self.folder / port.PROGRAM), "a.iso", self.folder / "try", []),
                                 (False, f"\n{words}\n"))

    @unittest.skipUnless(os.name == "nt", "elsewhere an open file can be deleted")
    def test_game_that_is_still_open(self):
        (self.folder / "try").mkdir()
        with (self.folder / "try" / port.LOG).open("w"), self.assertRaisesRegex(Trouble, "^The game of an earlier start is still open. Close its window first.$"):
            port.start(self.stand_in("ended"), "a.iso", self.folder / "try", [])

    def test_its_own_places(self):
        """Settings, log and recorded buttons lie in the folder of the kit, if the maker does not name others."""
        seen = []
        with mock.patch.object(port.subprocess, "Popen", side_effect=lambda command, **_: seen.append(command) or mock.Mock(poll=lambda: 0, returncode=0)):
            its = port.Port(self.folder / port.PROGRAM)
            for more in (["--log", str(self.folder / "own.log")], ["--input", "a"], ["--log"]):
                said_by(port.start, its, "a.iso", self.folder / "try", ["--mod", "x", *more])
        self.assertNotIn("--record", seen[1])
        options = dict(zip(seen[0][1::2], seen[0][2::2]))
        self.assertEqual({name: Path(options[name]).relative_to(self.folder).as_posix() for name in ("--settings", "--record", "--log")},
                         {"--settings": "try/ae3-port.ini", "--record": "try/buttons.txt", "--log": "own.log"})

    def test_stopped_by_the_maker(self):
        game = mock.Mock(poll=mock.Mock(side_effect=KeyboardInterrupt))
        with mock.patch.object(port.subprocess, "Popen", return_value=game), self.assertRaises(KeyboardInterrupt):
            port.start(port.Port(self.folder / port.PROGRAM), "a.iso", self.folder / "try", [])
        game.kill.assert_called_once()


class Places(Case):
    """Where the port and the discs can be."""

    def setUp(self):
        self.home = Path(self.enterContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True)))
        self.kit.notes.unlink(missing_ok=True)

    def put(self, path, contents):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents if isinstance(contents, str) else json.dumps(contents), encoding="utf-8")
        return path

    def test_port_that_somebody_names(self):
        for given in (self.port, self.port / ("AE3-port.exe" if os.name == "nt" else port.PROGRAM), str(self.port) + os.sep):
            self.kit.notes.unlink(missing_ok=True)
            self.assertTrue(port.find_port(self.kit, given).program.samefile(self.port / port.PROGRAM))
            self.assertTrue(port.find_port(self.kit, None).image.parent.samefile(self.port))  # it remembers it
        with self.assertRaisesRegex(Trouble, r"There is no ae3-port\.exe in "):
            port.find_port(self.kit, self.home)

    def test_port_of_the_launcher(self):
        ports = self.home / "ports/ae3-port"
        self.put(ports / "0.1.4" / port.PROGRAM, "")
        with mock.patch.dict("os.environ", {"OPEN_APE_HOME": str(self.home)}):
            for wrong in (None, "{", [], {"version": 3}, {"version": "0.1.3"}, {}):  # none of them is a port
                if wrong is not None:
                    self.put(ports / "in-use.json", wrong)
                with self.subTest(wrong), self.assertRaisesRegex(Trouble, "The kit does not know where the port is. Name the folder of ae3-port.exe once"):
                    port.find_port(self.kit, None)
            self.put(ports / "in-use.json", {"version": "0.1.4"})
            self.assertEqual(port.find_port(self.kit, None).program, ports / "0.1.4" / port.PROGRAM)

    def test_port_beside_the_kit(self):
        program = self.put(self.kit.top / port.PROGRAM, "")
        self.addCleanup(program.unlink)
        self.assertEqual(port.find_port(self.kit, None).program, program)

    def test_asks_for_the_port(self):
        with mock.patch.object(port, "is_console", return_value=True), mock.patch.object(port, "ask", return_value=f'"{self.port}"'):
            self.assertTrue(said_by(port.find_port, self.kit, None)[0].program.samefile(self.port / port.PROGRAM))

    def test_discs_that_somebody_names(self):
        found = port.find_discs(self.kit, [self.discs["jp"], self.discs["us"]])
        self.assertEqual(found, {"jp": self.discs["jp"], "us": self.discs["us"]})
        self.assertEqual(port.find_discs(self.kit), found)
        self.kit.remember("disc us", self.home / "gone.iso")
        self.assertEqual(port.find_discs(self.kit), {"jp": self.discs["jp"]})
        for path, words in ((self.home / "gone.iso", "cannot be read"), (self.put(self.home / "a.iso", "no"), r"cannot be used: this is not the image of a disc\. The kit needs an image \(\.iso\) of one of")):
            with self.assertRaisesRegex(Trouble, words):
                port.find_discs(self.kit, [path])

    def test_stale_image_does_not_hide_a_disc(self):
        for path in (self.discs["jp"], self.put(self.home / "damaged.iso", "no")):
            self.kit.remember("disc us", path)
            with self.subTest(path=path), mock.patch.object(port, "places_of_the_discs", return_value=[self.discs["us"]]):
                self.assertEqual(port.find_discs(self.kit), {"us": self.discs["us"]})
        self.kit.remember("disc us", self.discs["us"])
        with mock.patch.object(port, "places_of_the_discs", return_value=[self.discs["jp"]]):
            self.assertEqual(port.find_discs(self.kit, [self.discs["eu"]]), self.discs)

    def test_discs_of_the_launcher(self):
        with mock.patch.dict("os.environ", {"OPEN_APE_HOME": str(self.home)}):
            for entry in ({"Path": str(self.home / "gone.iso")}, {"Path": 3}, 3, {"Path": str(self.put(self.home / "a.iso", "no"))}, {}):
                self.put(self.home / "launcher.json", {port.GAME: entry})
                self.assertEqual(port.find_discs(self.kit), {})
            self.put(self.home / "launcher.json", {port.GAME: {"Path": str(self.discs["eu"])}})
            self.assertEqual(port.find_discs(self.kit), {"eu": self.discs["eu"]})

    def test_disc_of_the_player(self):
        """The port writes the image into its settings."""
        self.assertTrue(port.documents().is_dir() or os.name != "nt")
        settings = self.home / "Open-Ape/Ape Escape 3/ae3-port.ini"
        with mock.patch.dict("os.environ", {"LOCALAPPDATA": str(self.home)}), mock.patch.object(port, "documents", return_value=self.home):
            port.os.environ.pop("OPEN_APE_HOME")
            self.assertEqual(port.find_discs(self.kit), {})
            for text in ("no settings", "[game]\ndisc =\n", "[game]\ndisc = 100% gone.iso\n"):
                self.put(settings, text)
                self.assertEqual(port.find_discs(self.kit), {})
            self.put(settings, f"\ufeff; the settings of the port\n[game]\ndisc = {self.discs['us']}\npal_disc =\njp_disc = {self.discs['jp']}\ncards = cards\n")
            self.assertEqual(port.find_discs(self.kit), {"us": self.discs["us"], "jp": self.discs["jp"]})

    def test_one_disc(self):
        """The first version that is wanted and there."""
        port.find_discs(self.kit, [self.discs["jp"], self.discs["eu"]])
        for wanted, short in ((kit.RELEASES, "eu"), (kit.RELEASES[2:], "jp"), ((), "eu"), (kit.RELEASES[:1], None)):
            if short:
                self.assertEqual(port.need_disc(self.kit, (), wanted)[:2], (next(release for release in kit.RELEASES if release.short == short), self.discs[short]))
        with self.assertRaisesRegex(Trouble, r"^It needs the image of your disc \(the American version\)\. Name it once"):
            port.need_disc(self.kit, (), kit.RELEASES[:1])
        with mock.patch.object(port, "is_console", return_value=True), mock.patch.object(port, "ask", return_value=str(self.discs["us"])):
            self.assertEqual(said_by(port.need_disc, self.kit, (), kit.RELEASES[:1])[0][1], self.discs["us"])

    def test_check_needs_the_requested_game(self):
        mod = kit.read_mod(self.make_mod("compare"))
        entry = {"id": "compare", "state": "fits", "says": []}
        partial = {"format": 1, "disc": "", "compared": False}
        for fields in ({"disc": "eu"}, {"disc": "eu", "compared": False}, {"disc": "eu", "compared": 1},
                       {"disc": "us", "compared": True}, {"disc": "", "compared": True}, {"compared": True}):
            answer = json.dumps({"format": 1, **fields}) + "\n" + json.dumps(entry)
            its = mock.Mock()
            its.says.return_value = answer
            with self.subTest(fields), self.assertRaisesRegex(Trouble, "European"):
                port.check(its, self.discs["eu"], mod, "9.8.7")
            its.says.assert_called_once()
        its = mock.Mock()
        its.says.side_effect = [json.dumps(partial) + "\n" + json.dumps(entry), "x: fits"]
        self.assertEqual(port.check(its, None, mod, "9.8.7"), (entry, []))

    def test_partial_comparison_stops_check_try_and_zip(self):
        self.tell_the_kit()
        self.make_mod("partial", discs=["us"])
        for command in ("check", "try", "zip"):
            program = made_up.Port()
            program.says = mock.Mock(return_value='{"format":1,"disc":"us","compared":false}\n{"id":"partial","state":"fits","says":[]}')
            with self.subTest(command):
                printed, code = self.run_kit(command, "partial", program=program)
                self.assertEqual(code, 1)
                self.assertIn("could not confirm a comparison", printed)
                self.assertNotIn("it fits", printed)
                self.assertFalse(program.starts)
                self.assertFalse((self.kit.top / "mods/partial-1.0.0.zip").exists())

    def test_check(self):
        """What the port says about a mod, once for a program and once for its maker."""
        mod = kit.read_mod(self.make_mod("plain"))
        its = made_up.Port({made_up.EU: ("left out", ["Why."])}, ["Do this."])
        entry = {"id": "x", "state": "left out", "why": "broken", "says": ["Why."], "sum": made_up.mod_sum(mod.folder)}
        self.assertEqual(port.check(its, self.discs["eu"], mod, "9.8.7"), (entry, ["Do this."]))
        with self.assertRaisesRegex(Trouble, r"^The port has seen no mod: There is no such folder\.$"):
            port.check(mock.Mock(says=lambda disc, options: '{"format": 1, "says": ["There is no such folder"]}'), self.discs["eu"], mod, "9.8.7")
        for answer in ('{"format": 2}\n{"id": "x"}', "[]\n[]", '{"id": "x"}', "Mods: 1 on"):  # one of another release
            with self.subTest(answer), self.assertRaisesRegex(Trouble, "^The port answers in a way that this kit does not know. Take both from the same release: https://"):
                port.check(mock.Mock(says=lambda disc, options, answer=answer: answer), self.discs["eu"], mod, "9.8.7")


if __name__ == "__main__":
    unittest.main()
