"""The second program file, for Proton.  python -m unittest discover -s tools/tests"""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import release  # noqa: E402
from for_wine import END, NAME, for_wine  # noqa: E402

BASE = 0x140000000


def program(sections=2, headers=0x400, relocations=True):
    """A small 64-bit program: .text with three addresses in it, and the list of these. Its header is as the linker writes it."""
    data = bytearray(0x800)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 0x3C, 0x80)
    struct.pack_into('<4s2H12x2H', data, 0x80, b'PE\0\0', 0x8664, sections, 240, 0x22)
    optional = 0x98
    struct.pack_into('<H', data, optional, 0x20B)
    struct.pack_into('<Q2I', data, optional + 24, BASE, 0x1000, 0x200)
    struct.pack_into('<3I', data, optional + 56, 0x3000, headers, 0x1234)  # SizeOfImage, SizeOfHeaders, CheckSum
    if relocations:
        struct.pack_into('<2I', data, optional + 112 + 5 * 8, 0x2000, 16)
    for i, (name, at) in enumerate(((b'.text', 0x400), (b'.reloc', 0x600))):
        struct.pack_into('<8s4I', data, optional + 240 + 40 * i, name, 0x1F0, 0x1000 * (i + 1), 0x200, at)
    for at, value in ((0x410, 0x1010), (0x420, 0x2000), (0x5E8, 0x1100)):
        struct.pack_into('<Q', data, at, BASE + value)
    struct.pack_into('<2I4H', data, 0x600, 0x1000, 16, 0xA010, 0xA020, 0xA1E8, 0)  # one page with three addresses and a filler
    return bytes(data)


class ForWine(unittest.TestCase):
    def setUp(self):
        self.old = program()
        self.new = for_wine(self.old)

    def test_asks_for_the_low_addresses(self):
        base, = struct.unpack_from('<Q', self.new, 0x98 + 24)
        size, = struct.unpack_from('<I', self.new, 0x98 + 56)
        self.assertEqual((base, size), (0, END))
        header = (release.ROOT / 'runtime/memory.h').read_text(encoding='utf-8')
        self.assertIn('drawing_third{0x36800000, 0x37800000}', header)  # the highest one but the scratchpad, which END has to reach
        self.assertGreater(END, 0x37800000)

    def test_sections(self):
        count, = struct.unpack_from('<H', self.new, 0x80 + 6)
        self.assertEqual(count, 3)
        name, length, start, size, place = struct.unpack_from('<8s4I', self.new, 0x98 + 240 + 80)
        self.assertEqual((name.rstrip(b'\0'), start, start + length, size, place), (b'.free', 0x3000, END, 0, 0))
        flags, = struct.unpack_from('<I', self.new, 0x98 + 240 + 80 + 36)
        self.assertEqual(flags >> 28, 0)  # nobody can read, write or run what is there

    def test_addresses_fit_to_the_header(self):
        self.assertEqual([struct.unpack_from('<Q', self.new, at)[0] for at in (0x410, 0x420, 0x5E8)], [0x1010, 0x2000, 0x1100])

    def test_everything_else_is_the_same(self):
        self.assertEqual(len(self.new), len(self.old))
        changed = {at for at in range(len(self.old)) if self.old[at] != self.new[at]}
        allowed = {*range(0x86, 0x88), *range(0x98 + 24, 0x98 + 32), *range(0x98 + 56, 0x98 + 60), *range(0x98 + 64, 0x98 + 68), *range(0x98 + 320, 0x98 + 360)}
        for at in (0x410, 0x420, 0x5E8):
            allowed |= set(range(at, at + 8))
        self.assertLessEqual(changed, allowed)
        self.assertEqual(for_wine(self.old), self.new)

    def test_refuses(self):
        for data, why in ((b'MZ' + bytes(0x100), 'not a 64-bit Windows program'), (program(relocations=False), 'cannot be moved'), (program(headers=0x1D8), 'no room'), (self.new, 'no room')):
            with self.subTest(why=why), self.assertRaisesRegex(ValueError, why):
                for_wine(data)

    def test_in_an_archive(self):
        files = {'ae3-port.exe': self.old, NAME: self.new}
        release.look_at_second_file(files)
        for wrong in ({**files, NAME: self.old}, {'ae3-port.exe': self.old}):
            with self.assertRaisesRegex(release.Refused, 'is not what tools/for_wine.py makes'):
                release.look_at_second_file(wrong)

    def test_the_program_starts_this_file(self):
        source = (release.ROOT / 'runtime/memory.cpp').read_text(encoding='utf-8')
        self.assertIn('L"-wine.exe"', source)
        self.assertEqual(NAME, f'{release.NAME}-wine.exe')


if __name__ == '__main__':
    unittest.main()
