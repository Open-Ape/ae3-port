"""Images of discs, whole and damaged ones, and what lies packed in them."""
import io
import random
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from modkit import disc as discs

from . import made_up


class Image(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory(ignore_cleanup_errors=True)))

    def test_every_file(self):
        for version in (made_up.US, made_up.EU, made_up.JP):
            with self.subTest(version), discs.Disc(made_up.make_disc(self.folder, version, {"deep/er/file ä.txt": b"text"})) as disc:
                self.assertEqual(disc.release, version)
                wanted = {f"debug/{language}/{path}": data for language in made_up.LANGUAGES[version]
                          for path, data in {**made_up.files_for(language), "deep/er/file ä.txt": b"text"}.items()}
                self.assertEqual({path: disc.read(place) for path, place in disc.archive.items() if path.startswith("debug/")}, wanted)
                name = f"debug/{made_up.LANGUAGES[version][0]}/system/ui.pck.sz"
                self.assertEqual([entry for entry, _ in discs.package(disc.contents(name))], ["arrow.tm2", "arrow.clut"])

    def test_program(self):
        with discs.Disc(made_up.make_disc(self.folder, made_up.EU)) as disc:
            program = disc.program()
        there = made_up.here(made_up.EU, 0x00700010)
        self.assertEqual(program.read(there, 4), struct.pack("<f", 9.81))
        self.assertEqual(list(program.places(struct.pack("<f", 9.81), 4)), [there])
        self.assertEqual(program.text(made_up.here(made_up.EU, 0x00700080)), "jump.power")
        self.assertEqual((program.read(0x100, 4), program.text(0x100), program.text(there)), (None, "", ""))

    def test_other_files(self):
        for name, contents in {"text": b"no disc", "nothing": b"", "game": made_up.image({"SLUS_123.45": b"x"}), "half": made_up.image({made_up.US: b"x"})}.items():
            path = self.folder / name
            path.write_bytes(contents)
            with self.subTest(name), self.assertRaises(ValueError):
                discs.Disc(path)

    def test_folder_in_itself(self):
        """In a damaged image. Each of these leads to all of them again, and nobody would see the end of that."""
        data = bytearray(made_up.image({f"FILE{number}": b"" for number in range(20)}))
        for at in (at for at in range(18 * 2048, 20 * 2048) if data.startswith(b"FILE", at)):
            data[at - 31:at - 27], data[at - 23:at - 19], data[at - 8] = struct.pack("<I", 18), struct.pack("<I", 2048), 2

        class Counted(io.BytesIO):
            reads = 0

            def read(self, size):
                self.reads += 1
                if self.reads > 100:
                    raise AssertionError("it goes around in circles")
                return super().read(size)
        self.assertEqual(discs.files_of_disc(Counted(data)), [])

    def test_damaged(self):
        """Whatever is wrong with an image, a ValueError says so. Nothing else happens, and nothing takes long."""
        good = made_up.make_disc(self.folder, made_up.US).read_bytes()
        dice, seen = random.Random(1), 0
        with_a_meaning = [*range(16 * 2048, 21 * 2048), *(at for at in range(good.index(b"VFI\0"), good.index(b"VFI\0") + 2048))]
        for turn in range(400):
            data = bytearray(good)
            if turn % 4 == 0:
                del data[dice.randrange(len(data)):]
            for _ in range(dice.randrange(1, 6)):
                if (at := dice.choice(with_a_meaning)) < len(data):
                    data[at] = dice.choice((0, 1, 0x7F, 0x80, 0xFF, dice.randrange(256)))
            path = self.folder / "damaged.iso"
            path.write_bytes(data)
            try:
                with discs.Disc(path) as disc:
                    for name in disc.archive:
                        try:
                            disc.contents(name)
                        except ValueError:
                            seen += 1
                    disc.program()
            except ValueError:
                seen += 1
        self.assertGreater(seen, 40)


class Packed(unittest.TestCase):
    def test_both_ways(self):
        for data in (b"", b"a", b"a text " * 500, random.Random(2).randbytes(5000)):
            self.assertEqual(discs.unpacked(made_up.packed(data)), data)

    def test_damaged(self):
        good = made_up.packed(b"a text " * 50)
        stream = zlib.compress(bytes(100000))[2:-4]
        for data in (b"", good[:3], good[:20], struct.pack("<I", 5) + good[4:], struct.pack("<I", 0xFFFFFFFF) + good[4:], struct.pack("<I", 100) + stream, b"\4\0\0\0\xff\xff\xff\xff"):
            with self.assertRaises(ValueError):
                discs.unpacked(data)

    def test_package(self):
        entries = [("arrow.tm2", b"12345"), ("a.b.clut", b""), ("x.y", b"6" * 100)]
        data = made_up.package(entries)
        self.assertEqual(discs.package(data), entries)
        dice = random.Random(3)
        for _ in range(2000):
            damaged = bytearray(data[:dice.choice((len(data), dice.randrange(len(data))))])
            for _ in range(dice.randrange(1, 4)):
                damaged[dice.randrange(len(damaged)) if damaged else 0:][:1] = bytes([dice.randrange(256)])
                if damaged:
                    damaged[dice.randrange(len(damaged))] = dice.choice((0, 0x7F, 0xFF))
            try:
                discs.package(bytes(damaged))
            except ValueError:
                pass

    def test_entries_with_the_same_bytes(self):
        """400 entries that all name the whole file, as contents or as their name, would be 100 MB."""
        names = 16 + 16 * 400
        for row in ((names, names + 2, 0, 1 << 18), (names + 4, names + 2, 0, 1)):
            data = (b"PCK\0" + struct.pack("<3I", 16, 400, 0) + struct.pack("<4I", *row) * 400 + b"a\0b\0").ljust((1 << 18) - 1, b"x") + b"\0"
            with self.subTest(row), self.assertRaisesRegex(discs.Damaged, "more in it than any that the game has"):
                discs.package(data)
        shared = (b"PCK\0" + struct.pack("<3I", 16, 2, 0) + struct.pack("<4I", 48, 50, 52, 8) * 2 + b"a\0b\0" + b"contents")  # as a maker's own tool may do it
        self.assertEqual(discs.package(shared), [("a.b", b"contents")] * 2)


if __name__ == "__main__":
    unittest.main()
