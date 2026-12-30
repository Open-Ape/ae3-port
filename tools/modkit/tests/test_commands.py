"""The commands beside build: what each one prints, what it writes, and what it hands to the port. The game, its discs and the port are those of made_up.py."""
import errno
import json
import os
import random
import re
import shutil
import struct
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest import mock

from modkit import kit, looking, making, packing, unpacking

from . import made_up
from .made_up import CLANG, Case, Port

ROOT = Path(__file__).resolve().parents[3]
PAGE = "https://github.com/Open-Ape/ae3-decomp/blob/" + "c0" * 20 + "/src/game/player.c"
EXAMPLE = ROOT / "tools/modkit/file-example/files/stage/seaside_a/fog.luc"
WAVE = '#include "ae3_mod.h"\nAE3_ON(start, (void)) { ae3_log("hello"); }\n'
FULL = OSError(errno.ENOSPC, "No space left on device")


def picture_of_the_port(points, says):
    """A picture with 4 points in each row, as the port writes it for the command textures."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + points[begin:begin + 16] for begin in range(0, len(points), 16))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", 4, len(points) // 16, 8, 6, 0, 0, 0)) + chunk(b"tEXt", b"ae3-port\0" + says.encode())
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class New(Case):
    def test_every_kind(self):
        for kind in making.KINDS:
            printed, code = self.run_kit("new", f"my-{kind}", "--kind", kind)
            folder = self.kit.top / "mods" / f"my-{kind}"
            files = [path.relative_to(folder).as_posix() for path in folder.rglob("*") if path.is_file()]
            with self.subTest(kind):
                self.assertEqual(code, 0)
                self.assertEqual(printed.split("\n\n")[0].split("\n")[1:], ["    mod.json", *("    " + name for name in sorted(set(files) - {"mod.json"}))])
                self.assertGreater(len(files), 1)
                self.assertTrue(printed.endswith(f"\n    python modkit try my-{kind}"))
                mod = kit.read_mod(folder)
                self.assertEqual((mod.id, mod.text["name"], mod.version, making.not_written_yet(mod)), (f"my-{kind}", f"My {kind}", "0.1.0", ["author", "about"]))

    def test_refused(self):
        self.make_mod("taken")
        for words, why in ((["My Mod"], '"My Mod" cannot be the id of a mod: it has 2 to 40 small letters, digits and -, and a letter first, as in "my-mod".'),
                           (["Super_Jump 2!"], 'as in "super-jump-2".'), (["a"], '"a" cannot be'), (["a" * 41], "cannot be"), (["7-days"], 'as in "my-mod".'),
                           (["con"], '"con" cannot be the id of a mod: Windows keeps this name for a device.'), (["lpt1"], '"lpt1" cannot be'),
                           (["eu"], '"eu" cannot be the id of a mod: behind the commands of the kit it means the European version of the game.'),
                           (["arrow-cursor"], "The kit has an example with the id arrow-cursor. Yours"),
                           (["camera-stick"], "The port brings a mod with the id camera-stick itself. Yours"),
                           (["taken"], 'a kit für mich/mods/taken is there already. "python modkit try taken" starts it, and a second one needs another name.'),
                           (["My", "Mod"], "What does Mod mean here? If the name of a folder or a file has a blank in it, put quotation marks around all of it."),
                           (["mine", "--sort", "file"], "There is no --sort here. python modkit new --help shows what there is."), (["mine"], "What shall it change? --kind picture, --kind number, --kind file, --kind code")):
            printed, code = self.run_kit("new", *words)
            self.assertEqual(code, 1)
            self.assertIn(why, printed)
        self.assertFalse((self.kit.top / "mods/mine").exists())
        self.assertEqual(self.run_kit("new", "large", "--kind", "Picture")[1], 0)

    def test_a_full_drive(self):
        """No half of a mod stays there: it would be in the way of the next try."""
        with mock.patch.object(shutil, "copyfile", side_effect=[None, FULL]):
            self.assertEqual(self.run_kit("new", "half", "--kind", "file"), ("There is no room left on the drive.", 1))
        self.assertFalse((self.kit.top / "mods/half").exists())
        self.assertEqual(self.run_kit("new", "half", "--kind", "file")[1], 0)

    def test_asks(self):
        with mock.patch.object(making, "is_console", return_value=True), mock.patch.object(making, "ask", side_effect=["", "7", "Number"]) as ask:
            printed, code = self.run_kit("new", "asked")
        self.assertEqual((code, ask.call_count), (0, 3))
        self.assertIn("  2  number: a number of the game, and a setting for it\n", printed)
        self.assertTrue((self.kit.top / "mods/asked/values.json").is_file())


class Find(Case):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.tell_the_kit()

    def finds(self, word, expected, code=0):
        self.assertEqual(self.run_kit("find", *word.split()), (expected.strip("\n"), code))

    def test_function(self):
        for word in ("Player_jump", "playerjump", "player_j", "00100100", "func_00100100", "0x100100"):
            self.finds(word, f"""
Player_jump, a function
    void Player_jump(void *player, f32 power)
    American 00100100, European 00100140, Japanese 001000E0
    {PAGE}

To go around it:

    #include "game/player.h"

    AE3_WRAP(void, Player_jump, (Player *player, f32 power))
    {{
        AE3_NEXT(Player_jump)(player, power);
    }}""")

    def test_function_that_is_not_the_same_everywhere(self):
        self.finds("addChips", f"""
addChips, a function
    s32 addChips(s32 count)
    In the European version: s32 addChips(s32 count, s32 quiet)
    American 00100300, European 00100340, Japanese 001002E0
    {PAGE}

To go around it:

    AE3_WRAP(s32, addChips, (s32 count))
    {{
        return AE3_NEXT(addChips)(count);
    }}""")
        self.finds("radar", f"""
drawRadar, a function
    void drawRadar(void)
    American 00100400, European 00100440. Not in the Japanese version
    {PAGE}

To go around it:

    AE3_WRAP_IF_THERE(void, drawRadar, (void))
    {{
        AE3_NEXT(drawRadar)();
    }}""")
        self.finds("00100F80", f"""
In the American version there is no function at 00100F80. In the European one it is this:

func_PAL_00100F80, a function
    void func_PAL_00100F80(s32 language)
    European 00100F80. Not in the American and Japanese version
    {PAGE}
    A mod can only use it in a file with #define AE3_EXACT as its first line: it is not in the American version.

To go around it:

    #ifdef VERSION_SCES_53642
    AE3_WRAP(void, func_PAL_00100F80, (s32 language))
    {{
        AE3_NEXT(func_PAL_00100F80)(language);
    }}
    #endif""")

    def test_function_that_needs_care(self):
        self.finds("waitForPicture", f"""
waitForPicture, a function
    void waitForPicture(void)
    American 00100900, European 00100940, Japanese 001008E0
    {PAGE}
    It is closed: a mod can call it, but neither go around it nor replace it, because the port does its work itself.""")
        self.finds("00100700", f"""
say, a function
    void say(const char *format, ...)
    American 00100700, European 00100740, Japanese 001006E0
    {PAGE}
    A mod can only use it in a file with #define AE3_EXACT as its first line: it takes any number of arguments (...).
    A mod can call it, but not go around it, because nobody can hand such arguments on.""")
        for word, sentence in (("00100804", "00100804 lies inside of this function:"), ("Matrix", "exact"), ("Matrix", "first line: it takes 128 bits as argument 2."),
                               ("00100B00", "first line: it leaves something behind that some of its callers use."), ("Player_place", "first line: it gives back a structure."),
                               ("00100A00", "and the game has it a second time as func_00100A80. Whoever changes one changes both.")):
            with self.subTest(word):
                self.assertIn(sentence.replace("exact", "A mod can only use it in a file with #define AE3_EXACT as its"), self.run_kit("find", word)[0])

    def test_variables_and_numbers(self):
        self.finds("gravity", """
gravity, a variable of the type f32
    American 00700010, European 00700050, Japanese 006FFFF0
    On your disc: 9.81
    In values.json: { "at": "00700010", "kind": "f32", "was": 9.81, "is": 9.81 }""")
        self.finds("00700014", """
chips, a variable of the type s32
    American 00700014, European 00700054, Japanese 006FFFF4
    On your disc: 3
    In values.json: { "at": "00700014", "kind": "s32", "was": 3, "is": 3 }""")
        self.finds("stepLength", """
stepLength, a variable of the type f32
    American 00700018, European 00700058, Japanese 006FFFF8
    It is a number inside of a calculation: Player_jump has its own copy of it, and a change here does nothing.
    Go around that function instead.""")
        for written in ("9.81", "9,81", "9.81f", "+9.81"):
            self.finds(written, """
In the program of your American disc, 9.81 stands at:
  00700010  gravity

More about one of them: python modkit find <its address>""")
        self.finds("0.7", """
It is part of a calculation at these places. Only program code can change that:
  00700018  in Player_jump""")
        self.finds("3.25", "3.25 stands nowhere in the program of your American disc.", 1)
        for digits in (39, 400):
            self.finds("9" * digits + ".0", "No number of the game can be as large as that.", 1)

    def test_names_that_the_game_has_for_numbers(self):
        self.finds("power", """
Texts in the program of your American disc:
  "jump.power" with 00700044 = 0, 00700048 = 100, 0070004C = 0.5, 00700050 = 42.5

More about one of them: python modkit find <its address>""")
        self.finds("00700050", """
00700050, D_00700030 + 0x20, the game calls it "jump.power"
    American 00700050, European 00700090, Japanese 00700030
    On your disc: 42.5
    In values.json: { "at": "00700050", "kind": "f32", "was": 42.5, "is": 42.5 }""")
        self.assertIn('{ "at": "00700044", "kind": "f32", "was": 0, "is": 0 }', self.run_kit("find", "00700044")[0])  # a 0 among decimal numbers
        self.finds("00700080", """
00700080, D_00700030 + 0x50
    American 00700080, European 007000C0, Japanese 00700060
    On your disc: "jump.power\"""")

    def test_addresses_of_other_things(self):
        """They are other numbers in each version, so the thing itself is shown."""
        self.finds("players", """
players, a variable of the type Player *[2]
    American 00700020, European 00700060, Japanese 00700000
    On your disc: the address of the function Player_jump""")
        self.finds("00700024", """
00700024, players + 0x4
    American 00700024, European 00700064, Japanese 00700004
    On your disc: the address of chips""")
        self.finds("00700040", """
00700040, D_00700030 + 0x10
    American 00700040, European 00700080, Japanese 00700020
    On your disc: the address of "jump.power\"""")

    def test_several(self):
        self.finds("jump", """
Functions:
  Player_jump                              void Player_jump(void *player, f32 power)

Texts in the program of your American disc:
  "jump.power" with 00700044 = 0, 00700048 = 100, 0070004C = 0.5, 00700050 = 42.5

More about one of them: python modkit find <its name>""")
        with mock.patch.object(looking, "MOST", 2):
            few, all_ = self.run_kit("find", "player")[0], self.run_kit("find", "player", "--all")[0]
        self.assertIn(" more. A longer word gives fewer of them, --all shows all.", few)
        self.assertNotIn(" more. ", all_)
        self.assertEqual(sum(line.startswith("  Player_") for line in few.split("\n")), 2)
        self.assertEqual(sum(line.startswith("  Player_") for line in all_.split("\n")), 4)

    def test_files(self):
        self.assertIn("python modkit unpack jp --only", self.run_kit("find", "only_japan")[0])
        self.finds("start.luc", """
Files, as a mod names them:
  files/stage/seaside_a/start.luc                              on all three discs
  files/stage/only_japan/start.luc                             on the Japanese disc

To look into a file: python modkit unpack us --only <a part of its path>""")
        self.finds("files/stage/seaside_a start", """
Files, as a mod names them:
  files/stage/seaside_a/start.luc                              on all three discs

To look into a file: python modkit unpack us --only <a part of its path>""")

    def test_first_calls(self):
        """After a start with `try --calls`: what ran for the first time behind the last mark. The addresses are those of the version that ran."""
        folder = self.kit.top / "try"
        self.finds("--calls", "There is no such start yet: python modkit try <your mod> --calls", 1)
        for nothing in ((), ("",), ("_",)):
            self.assertEqual(self.run_kit("find", *nothing), ("What shall it look for? A part of a name is enough: python modkit find jump", 1))
        folder.mkdir()
        (folder / "first calls.txt").write_text("# ae3 coverage 1\r\nanswered 00100940\r\n5 00100140\r\n30 00100240\r\n30 00100B40\r\n31 00999999\r\n40 00100F80\r\n", encoding="utf-8")
        log = "   0.0  The disc: SCES_536.42, the European version of Ape Escape 3\n"
        (folder / "ae3-port.log").write_text(log, encoding="utf-8")
        self.finds("--calls", "Nobody has pressed F9 in that start. Press it right before something happens for the first time.", 1)
        (folder / "ae3-port.log").write_text(log + "".join(f"   0.{n}  The player has marked this moment: number {n}, field {n * 10}\n" for n in (1, 2)), encoding="utf-8")
        self.finds("--calls", """
Since your last mark, at field 20, these ran for the first time:
       30 Player_speed                             f32 Player_speed(void *player)
       30 func_00100B00                            void func_00100B00(s32 door)
       40 func_PAL_00100F80                        void func_PAL_00100F80(s32 language)

More about one of them: python modkit find <its name>""")
        with mock.patch.object(looking, "MOST", 1):
            self.finds("--calls 0", """
Since field 0 these ran for the first time:
        5 Player_jump                              void Player_jump(void *player, f32 power)
  and 3 more. --all shows all.

More about one of them: python modkit find <its name>""")
        self.finds("--calls 41", "Since field 41 no function ran that had not run before in that start.", 1)
        self.finds("--calls jump", '"jump" is no field. A field is a number, as the log of the port has it: python modkit find --calls 1200', 1)

    def test_nothing(self):
        self.finds("gravty", 'Nothing in the game has "gravty" in its name. Did you mean gravity?', 1)
        self.finds("xyz", 'Nothing in the game has "xyz" in its name. A shorter part of a word can find more: the makers of the game liked short names, as swm for swimming.', 1)
        for place in ("00000100", "02000000", "D_FFFFFFFF"):
            self.finds(place, f"Nothing of the game lies at {place[-8:]}: its program and its variables are between 00100000 and 02000000.", 1)
        self.assertIn('Nothing in the game has "facade" in its name.', self.run_kit("find", "facade")[0])  # and is no address, though its letters could be one

    def test_without_a_disc(self):
        alone = made_up.make_kit(self.enterContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True)))
        with mock.patch.object(self, "kit", alone):
            self.assertIn("It has no value when the game starts, or the kit does not know a disc of yours.", self.run_kit("find", "gravity")[0])
            self.finds("9.81", 'To look for a number the kit needs the image of your disc. Name it once: --disc "D:/Games/my disc.iso"', 1)



class Check(Case):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.tell_the_kit()

    def test_what_the_port_says(self):
        self.make_mod("plain")
        self.assertEqual(self.run_kit("check", "plain"), ("plain 1.0.0\n  On all three discs it fits.", 0))
        port = Port({made_up.EU: ("left out", ["It wants more.", "And more."]), made_up.JP: ("fits", ["a wins over b"])}, ["say it"])
        self.assertEqual(self.run_kit("check", "plain", program=port), ("""plain 1.0.0
  On the American disc it fits.
  On the European disc it does not run: It wants more.
    And more.
  On the Japanese disc it fits.
    a wins over b
  For you: say it""", 1))
        self.make_mod("two", discs=["us", "jp"])
        self.assertEqual(self.run_kit("check", "two"), ("two 1.0.0\n  On the American and Japanese discs it fits.", 0))

    def test_another_release(self):
        """Building it again with the same kit would give the same again."""
        self.make_mod("plain")
        for why, version, is_told in (("older", "9.9.0", True), ("newer", "9.0.0", True), ("older", "9.8.7", False), ("broken", "9.9.0", False)):
            port = Port({made_up.US: ("left out", ["It has to be built again."])}, why=why, version=version)
            self.assertEqual(f"  For you: This kit is 9.8.7, and the port is {version}. Take the kit of the same release: https://" in self.run_kit("check", "plain", program=port)[0], is_told)

    def test_number_in_a_calculation(self):
        """The port knows only its address. The kit names the way to the function."""
        self.make_mod("number")
        port = Port({made_up.US: ("left out", ["values.json, line 4: the number at 00700018 is part of a calculation."])})
        self.assertIn("is part of a calculation. python modkit find 00700018 names the function.", self.run_kit("check", "number", program=port)[0])

    def test_discs_that_are_not_there(self):
        kit_ = made_up.make_kit(self.enterContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True)))
        with mock.patch.object(self, "kit", kit_):
            self.make_mod("plain")
            self.make_mod("europe", discs=["eu"])
            self.assertEqual(self.run_kit("check", "plain"), ("The kit does not know where the port is. Name the folder of ae3-port.exe once: --port C:/Games/ae3-port", 1))
            self.assertEqual(self.run_kit("check", "plain", "--port", self.port), (
                "To compare the mod with the game the kit needs the image of your disc (the American or European or Japanese version). Name it once, and the kit remembers it: "
                '--disc "D:/Games/my disc.iso"', 1))
            self.assertEqual(self.run_kit("check", "plain", "--disc", self.discs["jp"]), (
                "plain 1.0.0\n  On the Japanese disc it fits.\n  Not compared with the American and the European version: the kit does not know an image of these discs (--disc).", 0))
            self.assertIn("needs the image of your disc (the European version).", self.run_kit("check", "europe")[0])
            self.assertIn("a kit für mich/modkit.ini cannot be used: this is not the image of a disc.", self.run_kit("check", "plain", "--disc", self.kit.notes)[0])

    def test_files_from_the_second_disc(self):
        """The port gets the image of the Japanese disc that the kit knows. Without one the check says so, and that is no mistake of the mod."""
        entry = {"disc": "jp", "files": ["stage/only_japan"], "what": "One more place", "needed": True}
        without = {made_up.US: ("left out", ["It needs the Japanese disc as well."])}
        folder = self.make_mod("second", from_disc=entry)
        port = Port()
        self.assertEqual(self.run_kit("check", "second", program=port), ("second 1.0.0\n  On all three discs it fits.", 0))
        self.assertEqual(port.asked[0], ["--mod", str(folder), "--jp-disc", str(self.discs["jp"]), "--check-mods", "json"])
        self.assertTrue(all("--jp-disc" in options for options in port.asked))
        self.run_kit("check", self.make_mod("plain").name, program=port)
        self.assertNotIn("--jp-disc", port.asked[-1])
        kit_ = made_up.make_kit(self.enterContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True)))
        with mock.patch.object(self, "kit", kit_):
            self.make_mod("second", from_disc=entry)
            kit_.remember("port", self.port)
            kit_.remember("disc us", self.discs["us"])
            port = Port(without, why="other_disc")
            printed, code = self.run_kit("check", "second", program=port)
            self.assertEqual((printed.split("\n")[1:], code), ([
                "  On the American disc it does not run: It needs the Japanese disc as well.",
                "  Not compared with the European and the Japanese version: the kit does not know an image of these discs (--disc).",
                "  Not looked at what it takes from the Japanese disc: the kit does not know an image of this disc (--disc)."], 0))
            self.assertNotIn("--jp-disc", port.asked[0])
            self.assertEqual(self.run_kit("zip", "second", program=port)[1], 0)
            self.assertEqual(self.run_kit("zip", "second", program=Port(without))[1], 1)  # another mistake counts all the same
            printed, code = self.run_kit("try", "second", program=port)
            self.assertEqual((printed.split(". ")[0], code, port.starts), ("The mod needs a second disc as well (the Japanese version)", 1, []))
            port = Port()
            self.assertEqual(self.run_kit("try", "second", "--disc", self.discs["jp"], program=port)[1], 0)
            self.assertEqual((port.discs, port.starts[0][2:4]), ([self.discs["us"]], ["--jp-disc", str(self.discs["jp"])]))
            self.run_kit("try", "second", "--", "--jp-disc", "another.iso", program=port)
            self.assertEqual(port.starts[1][2:], ["--jp-disc", "another.iso"])

    def test_files_that_are_new(self):
        self.make_mod("files", {"files/stage/seaside_a/START.luc": "function setupArea() end", "files.jp/stage/only_japan/start.luc": "setupArea = print", "files.us/system/ui.pck": "3", "Files.De/system/open.str": "4", "data/own.txt": "5"})
        self.assertEqual(self.run_kit("check", "files"), ("files 1.0.0\n  On all three discs it fits.", 0))
        self.make_mod("more", {"files/stage/seaside_a/Strat.luc": "1", "files/stage/seaside-a/start.luc": "2", "files/stage/only_japan/start.luc": "setupArea", "files.us/stage/only_japan/start.luc": "4"})
        self.assertEqual(self.run_kit("check", "more")[0].split("\n")[2:], [
            "  For you: files/stage/seaside-a/start.luc and files/stage/seaside_a/Strat.luc are new: no disc has a file with one of these names. The game only finds them if something "
            "names them, or if it reads the whole folder, as it does with the scripts of a stage.",
            "  For you: files/stage/seaside-a/start.luc is a new file, and the discs have one that is called nearly like that: stage/seaside_a/start.luc",
            "  For you: files/stage/seaside_a/Strat.luc is a new file, and the discs have one that is called nearly like that: stage/seaside_a/start.luc",
            "  For you: The American disc does not have files/stage/only_japan/start.luc and files.us/stage/only_japan/start.luc. There they are new files.",
            "  For you: The European disc does not have files/stage/only_japan/start.luc. There it is a new file."])

    def test_files_that_lie_wrong(self):
        """A file that no disc has is allowed. But often its folder or its name is a mistake, and then the game does nothing and says nothing."""
        in_place = "files/stage/seaside_a/fog.luc"
        there_is = "No disc has a folder {}, but there is stage/seaside_a. Did you mean " + in_place + "?"
        not_so = "The game does nothing with {}, because the names of its scripts end in .luc, with small letters. Call yours fog.luc"
        place = "The game looks for the scripts of a place in the folder of this place. For the first stage that is {}"
        for path, hint in (
                (in_place, None),
                ("files/seaside_a/fog.luc", there_is.format("seaside_a")),
                ("files/us/stage/seaside_a/fog.lua", there_is.format("us/stage/seaside_a")),
                ("files/stage/seasside_a/fog.luc", there_is.format("stage/seasside_a")),
                ("files.us/Stream/hello.txt", "No disc has a folder Stream, but there is sound/stream. Did you mean files.us/sound/stream/hello.txt?"),
                ("files/fog.luc", place.format(in_place)),
                ("files.eu/stage/fog.LUA", place.format("files.eu/stage/seaside_a/fog.luc")),
                ("files/stage/seaside_a/fog.lua", not_so.format("files/stage/seaside_a/fog.lua")),
                ("files/stage/seaside_a/fog.LUC", not_so.format("files/stage/seaside_a/fog.LUC")),
                ("files/stage/seaside_a/fog.luc.txt", not_so.format("files/stage/seaside_a/fog.luc.txt") +
                 ". The Explorer does not show the end of such a name before you switch on File name extensions there, under View"),
                ("files/my own folder/words.txt", None)):
            with self.subTest(path):
                folder = self.make_mod("wrong-place", {path: "fog"})
                printed, code = self.run_kit("check", "wrong-place")
                self.assertEqual([line for line in printed.split("\n") if "For you" in line and "new: no disc has a file" not in line], [f"  For you: {hint}"] if hint else [])
                self.assertIn(f"{path} is new: no disc has a file with this name.", printed)
                self.assertEqual(code, 0)
                shutil.rmtree(folder)

    def test_letters(self):
        """An editor can save a text in ways that the port and the game do not read."""
        script, values = "function setupArea(args) end -- gr\u00fcn", "[] // gr\u00fcn"
        way_out = 'The editor of Windows has that beside "Encoding", in the window of "Save as".'
        for encoding, is_marked in (("utf-8", False), ("cp1252", False), ("utf-8-sig", True), ("utf-16", True)):
            self.make_mod("letters", {"files.us/stage/seaside_a/start.luc": script.encode(encoding), "values.json": values.encode(encoding)})
            self.assertEqual([line for line in self.run_kit("check", "letters")[0].split("\n") if "UTF-8" in line], [
                *([f"  For you: values.json is not saved as UTF-8. {way_out}"] if encoding in ("cp1252", "utf-16") else []),
                *(["  For you: files.us/stage/seaside_a/start.luc begins with a mark that the game does not understand. Save it as UTF-8, and not as UTF-8 with BOM or as UTF-16. "
                   + way_out] if is_marked else [])], encoding)

    def test_script_in_place_of_the_game_s_own(self):
        """Without setupArea nothing of the place is there."""
        for name, script, why in (("alone", 'set_scene_eff("snow")', "it has no setupArea"), ("whole", "function setupArea(args) end", None),
                                  ("example", EXAMPLE.read_text(encoding="utf-8"), "it calls the setupArea of a script before it")):
            self.make_mod(name, {"files.us/stage/Seaside_a/start.luc": script, "files.us/stage/only_japan/start.luc": "that is a new one there"})
            printed = self.run_kit("check", name)[0]
            self.assertEqual([line for line in printed.split("\n") if "setupArea" in line], [
                "  For you: files.us/stage/Seaside_a/start.luc takes the place of the script that sets up Seaside_a, and cannot do that by itself: "
                f"{why}. Give yours a name of its own, and the game reads both"] if why else [])

    def test_scripts_that_come_too_early(self):
        """The game reads the scripts of a place by their names, and the last one that has a setupArea is the one that counts."""
        around = "local before = setupArea\nfunction setupArea(args)\n    before(args)\nend\n"
        for name, too_early in (("fog", True), ("Zebra", True), ("start-x", True), ("startx", False), ("z-fog", False)):
            self.make_mod(name.lower(), {f"files/stage/seaside_a/{name}.luc": around, f"files/system/{name}.luc": around, f"files/stage/seaside_a/{name}.txt": around})
            printed = self.run_kit("check", name.lower())[0]
            self.assertEqual([line for line in printed.split("\n") if "setupArea" in line], [
                f"  For you: The game never calls the setupArea in files/stage/seaside_a/{name}.luc. It reads the scripts of a place in the order of their names, capitals first, so "
                f"start.luc comes after yours and has one of its own. Give yours a name that comes behind, such as z-{name.lower()}.luc"] if too_early else [])
        self.make_mod("early", {"files/stage/seaside_a/Fog.luc": 'print("first")'})  # it may come first on purpose
        self.assertNotIn("setupArea", self.run_kit("check", "early")[0])

    @unittest.skipUnless(CLANG, "clang is not installed")
    def test_old_objects(self):
        folder = self.make_mod("code", {"source/main.c": WAVE})
        self.assertIn("  For you: source/main.c is not built yet: python modkit build code", self.run_kit("check", "code")[0])
        self.assertEqual(self.run_kit("build", "code")[1], 0)
        self.assertNotIn("For you", self.run_kit("check", "code")[0])
        os.utime(folder / "source/main.c", (2e9, 2e9))
        self.assertIn("  For you: source/main.c is newer than what has been built of it: python modkit build code", self.run_kit("check", "code")[0])


class Try(Case):
    SETTINGS = [{"key": "height", "name": "Height", "kind": "choice", "choices": [["double", "Double"], ["triple", "Triple"]], "usual": "double"},
                {"key": "snow", "name": "Snow", "kind": "tick", "usual": True}, {"key": "speed", "name": "Speed", "kind": "number", "from": -1, "to": 2.5, "step": 0.5, "usual": 1}]

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.tell_the_kit()

    def test_start(self):
        folder, port = self.make_mod("plain"), Port(log=["Mod plain: hello"])
        self.assertEqual(self.run_kit("try", "plain", "jp", "--", "--draw", "hidden", program=port), (
            "plain 1.0.0\n  On the Japanese disc it fits.\nThe game starts, Japanese. What the log says about mods:\n  Mod plain: hello", 0))
        self.assertEqual([*map(str, port.starts[0])], ["--mod", str(folder), "--draw", "hidden"])
        self.assertEqual((port.folders, port.discs), ([self.kit.top / "try"], [self.discs["jp"]]))
        self.run_kit("try", "plain", "--calls", "--", "--fields", "9", program=port)
        self.assertEqual(port.starts.pop(), ["--mod", str(folder), "--coverage", str(self.kit.top / "try/first calls.txt"), "--fields", "9"])
        port.discs.pop()
        for words in (["plain"], [folder], ["us", "--port", self.port]):  # the American one comes first. The last one is a mod called us, which nobody has
            with self.subTest(words):
                self.assertEqual(self.run_kit("try", *words, program=port)[1], 1 if words[0] == "us" else 0)
        self.assertEqual(port.discs[1:], [self.discs["us"]] * 2)
        self.assertIn("The game starts, European.", self.run_kit("try", "plain", "EU", program=port)[0])
        self.make_mod("japan", discs=["jp"])
        self.assertIn("The game starts, Japanese.", self.run_kit("try", "japan", program=port)[0])
        self.assertEqual(self.run_kit("try", "plain", program=Port(code=1))[1], 1)

    def test_settings(self):
        self.make_mod("set", settings=self.SETTINGS)

        def chosen(*words):
            port = Port()
            printed, code = self.run_kit("try", "set", *(word for one in words for word in ("--set", one)), program=port)
            if code:
                self.assertEqual(port.starts, [])
                return printed.split("\n")[-1]
            return json.loads((self.kit.top / "try/mods/list.json").read_text(encoding="utf-8"))
        self.assertEqual(chosen("height=triple", "snow=no", "speed=2.5"), {"format": 1, "mods": [{"id": "set", "on": True, "settings": {"height": "triple", "snow": False, "speed": 2.5}}]})
        self.assertEqual(chosen(), {"format": 1, "mods": [{"id": "set", "on": True, "settings": {}}]})  # nothing of the start before
        for word, sentence in (("height", '--set needs a key and a value, as in --set height=double. This is "height".'), ("hieght=double", 'mod.json has no setting with the key "hieght". It has height, snow and speed.'),
                               ("height=Triple", '"height" is double or triple: --set height=double'), ("snow=1", '"snow" is a tick: --set snow=yes or --set snow=no.'),
                               ("speed=3", '"speed" is a number from -1 to 2.5: --set speed=1'), ("speed=nan", '"speed" is a number from -1 to 2.5: --set speed=1')):
            self.assertEqual(chosen(word), sentence)

    def test_scripts(self):
        """A mod of the kit writes into the log what scripts say. It runs only beside a mod that has one."""
        def beside(id_):
            printed = self.run_kit("try", id_)[0]
            mods = json.loads((self.kit.top / "try/mods/list.json").read_text(encoding="utf-8"))["mods"]
            self.assertEqual("It has a script, so what-scripts-say runs beside it" in printed, len(mods) == 2)
            self.assertEqual((mods[0]["id"], mods[0]["on"]), (id_, True))
            return mods[1:]
        self.make_mod("weather", {"files.us/Stage/seaside_a/rain.LUC": "print(1)"})
        self.make_mod("no-weather", {"files/stage/seaside_a/rain.txt": "a", "source/rain.luc": "a"})
        settings = self.kit.top / "try/ae3-port.ini"
        settings.parent.mkdir(exist_ok=True)
        before = "[sound]\nvolume = 70\n; keep this\n"
        settings.write_text(before, encoding="utf-8")
        self.assertEqual(beside("weather"), [{"id": "what-scripts-say", "on": True}])
        expected = before + "[allowed code]\nwhat-scripts-say = ddc0122df9fd074bcfbbea1221bdb751b9a936020c49a6cac19a60552409c3f9\n"
        self.assertEqual(settings.read_text(encoding="utf-8"), expected)
        self.assertEqual((self.kit.top / "try/mods/what-scripts-say/code/a.o").read_bytes(), b"abc")
        (self.kit.top / "try/mods/what-scripts-say/code/old.o").write_bytes(b"of an older kit")
        self.assertEqual(len(beside("weather")), 1)
        self.assertEqual(settings.read_text(encoding="utf-8"), expected)
        self.assertFalse((self.kit.top / "try/mods/what-scripts-say/code/old.o").exists())
        other = "[allowed code]\nother = " + "1" * 64 + "\n"
        settings.write_text(other + "what-scripts-say = " + "2" * 64 + "\n" + before, encoding="utf-8")
        self.assertEqual(len(beside("weather")), 1)
        self.assertEqual(settings.read_text(encoding="utf-8"), expected[len(before):] + other.split("\n", 1)[1] + before)
        self.assertEqual(beside("no-weather"), [])

    def test_no_start(self):
        """With a mistake in it the game does not start, and nothing is written."""
        port = Port({made_up.US: ("left out", ["It wants more."])})
        self.make_mod("wrong")
        self.assertEqual(self.run_kit("try", "wrong", program=port)[1], 1)
        self.make_mod("code", {"source/main.c": WAVE + "x"})
        if CLANG:
            self.assertIn("code is not built: ", self.run_kit("try", "code", program=port)[0])
        self.assertEqual(port.starts, [])
        self.assertIn("try takes one mod and us, eu or jp: python modkit try my-mod us. If the name of a folder", self.run_kit("try", "wrong", "moon", program=port)[0])
        self.assertEqual(self.run_kit("try", "wrong", "--draw", "hidden", program=port),
                         ("There is no --draw here. python modkit try --help shows what there is. What stands behind a lone -- goes to the port as it is, for example: "
                          "-- --draw hidden --fields 3000", 1))
        self.assertEqual(self.run_kit("--what"), ("There is no --what here. python modkit --help shows what there is.", 1))
        self.assertIn("Only try and textures start the game, so nothing can stand behind -- here.", self.run_kit("check", "wrong", "--", "--draw", "hidden", program=port)[0])
        # try wrong --port "C:\\my games\\" --disc C:\\my.iso, as Windows hands it on
        self.assertIn('There is a quotation mark inside of this: C:/my games" --disc C:/my.iso\nMostly a folder ends with / in front of the second quotation mark then.',
                      self.run_kit("try", "wrong", "--port", 'C:\\my games" --disc C:\\my.iso', program=port)[0])


class OfTheDisc(Case):
    """unpack and textures: pieces of the game, for looking at."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.tell_the_kit()

    def unpacked(self, *words):
        folder = self.kit.top / "unpacked"
        shutil.rmtree(folder, ignore_errors=True)
        printed, code = self.run_kit("unpack", *words)
        self.assertEqual(code, 0, printed)
        self.assertTrue(printed.endswith("This is the game. Do not share it."))
        self.assertIn("belong to its makers", (folder / "DO NOT SHARE.txt").read_text(encoding="utf-8"))
        return {path.relative_to(folder).as_posix(): path.read_bytes() for path in folder.rglob("*") if path.is_file() and path.name != "DO NOT SHARE.txt"}, printed

    def test_unpack(self):
        files, printed = self.unpacked("us")
        self.assertEqual(files, {"us/stage/seaside_a/start.luc": made_up.FILES["stage/seaside_a/start.luc"], "us/system/ui.pck/arrow.tm2": made_up.picture("us"), "us/system/ui.pck/arrow.clut": b"\1\2\3\4" * 60})
        self.assertIn("Left out, because they are large: the spoken lines and the films. --all takes them too, and --only a part of the disc.", printed)
        files, printed = self.unpacked("EU", "--all")
        self.assertEqual(len(files), 5 * 5)
        self.assertNotIn("Left out", printed)
        self.assertEqual(set(self.unpacked(self.discs["jp"], "--only", "STAGE\\only_")[0]), {"jp/stage/only_japan/start.luc"})
        self.assertEqual(set(self.unpacked("us", "--only", "open.str")[0]), {"us/system/open.str"})  # one that is large, but somebody has asked for it

    def test_unpack_nothing(self):
        self.assertEqual(self.run_kit("unpack", "jp", "--only", "moon"), ('No file on this disc has "moon" in its path.', 1))
        self.assertIn("moon cannot be read", self.run_kit("unpack", "moon")[0])
        with mock.patch.object(unpacking.shutil, "disk_usage", return_value=mock.Mock(free=1000)):
            self.assertIn("and there are only 0 MB free. --only stage/seaside_a takes a part of it.", self.run_kit("unpack", "us")[0])
        kit_ = made_up.make_kit(self.enterContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True)))
        with mock.patch.object(self, "kit", kit_):
            self.assertIn('The kit does not know where the image of this disc is. Name it: python modkit unpack "D:/Games/my disc.iso"', self.run_kit("unpack", "eu")[0])
            self.assertEqual(self.run_kit("unpack", self.discs["eu"], "--only", "ui.pck")[1], 0)
            self.assertEqual(self.run_kit("unpack", "eu", "--only", "ui.pck")[1], 0)  # now it knows

    def test_ambiguous_unpack_names(self):
        folder = self.kit.top / "unpacked"
        for first, second in (("us/file", "us/FILE.sz"), ("us/name", "us/name/part"), ("us/a?", "us/a*"), ("us/other", "DO NOT SHARE.txt")):
            with self.subTest(name=second), self.assertRaisesRegex(kit.Trouble, "More than one path"):
                unpacking.destinations(folder, {"one": first, "two": second})

    def test_unpack_checks_the_whole_path(self):
        top = Path(self.enterContext(tempfile.TemporaryDirectory()))
        folder, elsewhere = top / "unpacked", top / "other"
        elsewhere.write_bytes(b"keep")
        for name in ("DO NOT SHARE.txt", "us/stage/seaside_a/start.luc", "us/system/ui.pck/arrow.clut"):
            with self.subTest(name=name):
                target = folder / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.hardlink_to(elsewhere)
                with self.assertRaises(kit.Trouble):
                    unpacking.unpack(self.kit, self.discs["us"], folder)
                self.assertEqual(elsewhere.read_bytes(), b"keep")
                self.assertTrue(target.samefile(elsewhere))
                self.assertEqual([path for path in folder.rglob("*") if path.is_file()], [target])
                shutil.rmtree(folder)

    def test_link_in_unpack_folder(self):
        top = Path(self.enterContext(tempfile.TemporaryDirectory()))
        folder, elsewhere = top / "unpacked", top / "other"
        folder.mkdir()
        elsewhere.mkdir()
        try:
            (folder / "us").symlink_to(elsewhere, target_is_directory=True)
        except OSError as problem:
            if getattr(problem, "winerror", None) != 1314 and not isinstance(problem, PermissionError):
                raise
            self.skipTest("This account cannot make symbolic links.")
        with self.assertRaisesRegex(kit.Trouble, "link"):
            unpacking.unpack(self.kit, self.discs["us"], folder)
        self.assertEqual(list(elsewhere.iterdir()), [])
        self.assertFalse((folder / "DO NOT SHARE.txt").exists())

    def test_names_for_windows(self):
        """A name in a .pck can have anything in it, and two can be the same."""
        self.assertEqual(unpacking.safe("com¹ .txt", set()), "_com¹ .txt")
        self.assertEqual(unpacking.safe("x" * 119 + ".end", set()), "x" * 119)
        taken = set()
        self.assertEqual([unpacking.safe(name, taken) for name in ("a.tm2", "A.tm2", "a.tm2", "..\\up/x.tm2", "con.tm2", "CON", "what?.", "", "x" * 300, "none", "none")],
                         ["a.tm2", "A (2).tm2", "a (3).tm2", ".._up_x.tm2", "_con.tm2", "_CON", "what_", "_", "x" * 120, "none", "none (2)"])

    def test_textures(self):
        port = Port(log=["Mods: none"])
        folder = self.kit.top / "textures/eu"
        folder.mkdir(parents=True)
        (folder / "0123.png").write_bytes(b"")
        printed, code = self.run_kit("textures", "eu", "--", "--fields", "3", program=port)
        self.assertEqual((code, port.discs), (0, [self.discs["eu"]]))
        self.assertEqual(port.starts, [["--mods", "off", "--textures-out", str(folder), "--fields", "3"]])
        self.assertTrue(printed.endswith("Mods: none\nPictures there now: 1. This is the game. Do not share it."), printed)


class Zip(Case):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.tell_the_kit()

    def zipped(self, id_, files, code=0, **entries):
        """({name in the zip: contents} or None, what the kit has printed)"""
        self.make_mod(id_, files, **entries)
        printed, its = self.run_kit("zip", id_)
        path = self.kit.top / "mods" / f"{id_}-1.0.0.zip"
        self.assertEqual((its, path.is_file()), (code, code == 0), printed)
        if code:
            return None, printed
        with zipfile.ZipFile(path) as file:
            self.assertEqual({entry.date_time for entry in file.infolist()}, {packing.DATE})
            return {name: file.read(name) for name in file.namelist()}, printed

    def test_good(self):
        """The mod in a folder of its own, without what a PC puts into folders by itself, and the same bytes every time."""
        files = {"data/text.txt": "mine", "textures/ä/a.png": b"picture", "source/make.bat": "echo", ".git/config": "x", "Thumbs.db": "x", "source/__pycache__/a.pyc": "x"}
        found, printed = self.zipped("good", files)
        self.assertEqual(set(found), {"good/mod.json", "good/data/text.txt", "good/textures/ä/a.png", "good/source/make.bat"})
        self.assertRegex(printed, r"a kit für mich/mods/good-1\.0\.0\.zip is ready, [\d,]+ bytes\.$")
        path = self.kit.top / "mods/good-1.0.0.zip"
        first = path.read_bytes()
        shutil.rmtree(self.kit.top / "mods/good")
        self.zipped("good", dict(reversed(files.items())))
        self.assertEqual(path.read_bytes(), first)
        with mock.patch.object(zipfile.ZipFile, "writestr", side_effect=FULL):  # then the old one stays as it is
            self.assertEqual(self.run_kit("zip", "good"), ("good 1.0.0\n  On all three discs it fits.\nThere is no room left on the drive.", 1))
        self.assertEqual(path.read_bytes(), first)
        self.assertEqual([there.name for there in path.parent.glob("good*.*")], [path.name])

    def test_never_drop_a_runtime_file(self):
        for number, name in enumerate(("code/.hidden.o", "code/SCES_536.42/.part.o", "data/.settings", "FILES.uk/.folder/level", "textures/.work/x.png")):
            with self.subTest(name):
                files = {name: "mine", "code/needs.json": "{}"}
                self.assertIn(f"The zip would leave out {name},", self.zipped(f"hidden-{number}", files, 1)[1])

    def test_metadata_and_files_for_people(self):
        files = {"Picture.png": "mine", "README.txt": "text", "License.txt": "license", "Source/explain.txt": "source",
                 "files/.DS_Store": "x", "files/desktop.ini": "x", "Source/.notes": "x", ".git/config": "x"}
        found, _ = self.zipped("extras", files)
        self.assertEqual(set(found), {"extras/mod.json", "extras/Picture.png", "extras/README.txt", "extras/License.txt", "extras/Source/explain.txt"})

    def test_zip_uses_the_bytes_compared_with_the_disc(self):
        folder = self.make_mod("edited", {"data/mine": b"mine"})
        real = packing.opened

        def read(data):
            if data == b"mine":
                (folder / "data/mine").write_bytes(b"edit")
            return real(data)

        with mock.patch.object(packing, "opened", read):
            printed, code = self.run_kit("zip", "edited")
        self.assertEqual(code, 0, printed)
        self.assertEqual((folder / "data/mine").read_bytes(), b"edit")
        with zipfile.ZipFile(folder.parent / "edited-1.0.0.zip") as archive:
            self.assertEqual(archive.read("edited/data/mine"), b"mine")

    def test_mod_changed_between_port_checks(self):
        folder = self.make_mod("changing", {"data/mine": "mine"})
        target = folder.parent / "changing-1.0.0.zip"
        target.write_bytes(b"old")

        class EditingPort(Port):
            def says(self, disc, options):
                answer = super().says(disc, options)
                if len(self.asked) == 1:
                    (folder / "data/mine").write_bytes(b"edit")
                return answer

        printed, code = self.run_kit("zip", "changing", program=EditingPort())
        self.assertEqual(code, 1)
        self.assertIn("The mod changed during the check", printed)
        self.assertEqual(target.read_bytes(), b"old")

    def test_what_a_maker_has_not_written_yet(self):
        self.run_kit("new", "begun", "--kind", "file")
        printed, code = self.run_kit("zip", "begun")
        self.assertEqual(code, 0)
        self.assertIn('  For you: "author" in mod.json still says "your name"\n  For you: "about" in mod.json still says "What it does, in a sentence or two."\n', printed)

    def test_not_as_long_as_something_is_wrong(self):
        self.make_mod("wrong")
        printed, code = self.run_kit("zip", "wrong", program=Port({made_up.JP: ("left out", ["It wants more."])}))
        self.assertEqual((code, printed.split("\n")[-1]), (1, "There is no zip as long as something is wrong."))
        self.assertFalse(list((self.kit.top / "mods").glob("wrong*.zip")))

    def test_a_file_in_the_hands_of_another_program(self):
        self.make_mod("held")
        with mock.patch.object(packing.zipfile, "ZipFile", side_effect=PermissionError(13, "Permission denied", "held-1.0.0.zip")):
            printed, code = self.run_kit("zip", "held")
        self.assertEqual((code, printed.split("\n")[-1]), (1, "Windows does not let the kit use held-1.0.0.zip. Is it open in another program? Below C:/Program Files nobody may "
                                                              "write at all, so the kit needs a folder of your own."))

    def test_programs(self):
        for number, (name, more) in enumerate((("tools/make.exe", ""), ("source/make.exe", ""), ("a.lnk", ""), ("data/x.JS", " Only below source/ a script may lie, for people to read."))):
            printed = self.zipped(f"program-{number}", {name: "x"}, 1)[1]
            self.assertTrue(printed.endswith(f"{name} is a program or a script for Windows. The launcher takes no mod with one, and no mod needs one.{more}"), printed)

    def test_files_of_the_game(self):
        """Whole files of any of the three discs, and parts of those that the maker has, under any name. Packed or not."""
        script, picture = made_up.FILES["stage/seaside_a/start.luc"], made_up.picture("jp")
        package = made_up.package([("mine.tm2", b"mine" * 30), ("theirs.tm2", picture)])
        words = "Files of the game must not be shared, so there is no zip:"
        for number, (name, data, sentence) in enumerate((
                ("files/stage/seaside_a/start.luc", script, "files/stage/seaside_a/start.luc is stage/seaside_a/start.luc as it is on the disc."),
                ("data/my own.txt", script, "data/my own.txt is stage/seaside_a/start.luc as it is on the disc."), ("files/x.luc.sz", made_up.packed(script), "files/x.luc.sz is stage/seaside_a/start.luc"),
                ("source/old", made_up.packed(script), "source/old is stage/seaside_a/start.luc"), ("source/arrow.tm2", picture, "source/arrow.tm2 is a part of system/ui.pck, arrow.tm2 on the disc."),
                ("files/system/ui.pck", package, "files/system/ui.pck has 1 of its 2 parts from the disc, for example theirs.tm2."),
                ("files/stage/seaside_a/start.luc", script[:-1] + b"!", "of files/stage/seaside_a/start.luc stands in the file of the same name on the disc."),
                ("files/system/ui.pck", made_up.package([("arrow.tm2", made_up.picture("us")[:-1] + b"!"), ("arrow.clut", b"\1\2\3\4" * 59 + b"\1\2\3!")]),
                 "of files/system/ui.pck stands in the file of the same name on the disc."))):
            printed = self.zipped(f"game-{number}", {name: data}, 1)[1]
            self.assertIn(words, printed)
            self.assertIn(sentence, printed)
            self.assertTrue(printed.endswith("Put work of your own in their place, or change the game with program code while it runs."))

    def test_a_pack_of_own_work(self):
        """The same names as in the game's pack, because the game looks for them, and nothing else of it."""
        mine = made_up.package([("arrow.tm2", random.Random(5).randbytes(len(made_up.picture("us")))), ("arrow.clut", random.Random(6).randbytes(240))])
        self.assertNotIn("% of", self.zipped("own-pack", {"files/system/ui.pck": mine})[1])

    def test_a_little_of_the_game(self):
        """A script that keeps a few lines of the game's: the maker hears of it."""
        own = b"".join(b"print(%d) -- a line of my own\n" % number for number in range(300))
        printed = self.zipped("little", {"files/stage/seaside_a/start.luc": own + made_up.FILES["stage/seaside_a/start.luc"][:640]})[1]
        self.assertRegex(printed, r"For you: \d+% of files/stage/seaside_a/start\.luc stands in the file of the same name on the disc\. Only work of your own may be shared\.")
        self.assertNotIn("% of", self.zipped("own", {"files/stage/seaside_a/start.luc": own, "files/system/open.str": bytes(5000)})[1])

    def test_large_files(self):
        """Films and sound are compared in samples, and that finds the same, also behind something of another length: they consist of blocks of 16 bytes."""
        dice = random.Random(4)
        theirs = dice.randbytes(60000)
        for mine, wanted in ((theirs, 1), (dice.randbytes(48) + theirs, 1), (theirs[16000:46000] + dice.randbytes(30000), 0.5), (dice.randbytes(60000), 0), (bytes(60000), 0)):
            for large in (1 << 20, 50000):
                with self.subTest(wanted, large=large), mock.patch.object(packing, "LARGE", large):
                    self.assertAlmostEqual(packing.share_of(mine, theirs), wanted, delta=0.05)

    def test_a_damaged_disc(self):
        """Its beginning is good, so the kit takes it for a disc, and then it ends too early."""
        self.make_mod("plain", {"files/stage/seaside_a/start.luc": "print(1) -- mine"})
        good = self.discs["us"].read_bytes()
        (self.kit.top / "short.iso").write_bytes(good[:good.index(b"VFI\0") + 6000])
        printed, code = self.run_kit("zip", "plain", "--disc", self.kit.top / "short.iso")
        self.tell_the_kit()
        self.assertEqual((code, printed.split("\n")[-1]), (1, "One of the images of your discs is damaged: the image ends in the middle of a file."))
        self.assertFalse((self.kit.top / "mods/plain-1.0.0.zip").exists())

    def test_pictures_of_the_command_textures(self):
        """Such a picture says itself which sum its points had, so it is known under any name, and as soon as somebody has painted on it, it is another one."""
        points = bytes((7 * i + 3) % 256 for i in range(64))
        says = f"{'0' * 32}-4x4-t8 {packing.texture_sum(points)} 0123456789abcdef"
        picture = picture_of_the_port(points, says)
        self.assertIn("textures/signs/any.png is the picture of the game as the command textures has written it, and nobody has painted on it yet.",
                      self.zipped("copied", {"textures/signs/any.png": picture}, 1)[1])
        for number, other in enumerate((picture_of_the_port(points[:-1] + b"\0", says), picture_of_the_port(points, "somebody else"), picture_of_the_port(points, ""),
                                        picture[:-40], picture.replace(b"IDAT", b"IDAt"), picture.replace(b"\0\0\0\x04\0\0\0\x04", b"\xff" * 8), picture[:20], b"")):
            with self.subTest(number):
                self.zipped(f"painted-{number}", {"textures/signs/any.png": other})

    def test_texture_sum(self):
        """It is the one that the port has: with the examples of FORMATS.md."""
        examples = re.findall(r"\| n = (\d+) \| `([0-9a-f]{32})` \|", (ROOT / "docs/mods/FORMATS.md").read_text(encoding="utf-8"))
        self.assertGreater(len(examples), 4)
        for size, sum_ in examples:
            self.assertEqual(packing.texture_sum(bytes((7 * i + 3) % 256 for i in range(int(size)))), sum_)


if __name__ == "__main__":
    unittest.main()
