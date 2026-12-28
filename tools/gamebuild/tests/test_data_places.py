"""The parts that say where data lies in another version (data_places.py), with made-up programs."""
import json
import random
import struct
import unittest

from gamebuild import data_places as d, versions

START = 0x00100000


def memory(pieces):
    result = bytearray(d.MEMORY.stop)
    for address, words in pieces.items():
        result[address:address + 4 * len(words)] = struct.pack(f"<{len(words)}I", *words)
    return bytes(result)


class Parts(unittest.TestCase):
    def test_the_file(self):
        for name in versions.TAGS:
            found = d.of(name)
            starts = [int(start, 16) for start, _ in found]
            self.assertEqual(starts[0], d.FIRST)
            self.assertTrue(all(a < b for a, b in zip(starts, starts[1:])) and starts[-1] < d.LAST)
            self.assertTrue(all(one[1] != two[1] for one, two in zip(found, found[1:])))
        self.assertEqual(sorted(json.loads(d.FILE.read_text(encoding="utf-8"))), sorted(versions.TAGS))

    def test_contents(self):
        """Two objects move by 0x100 and by 0x140. Between them lies something that only this version has."""
        numbers = random.Random(1)
        one, two = ([numbers.randrange(1, 1 << 16) for _ in range(40)] for _ in range(2))
        first, second = d.FIRST + 0x1000, d.FIRST + 0x1000 + 160 + 16
        american = memory({first: one, first + 160: [7, 7, 7, 7], second: two})
        other = memory({first + 0x100: one, first + 0x100 + 160: [8] * 20, second + 0x140: two})
        contents = d.from_contents(american, other, d.FIRST, d.CONTENTS)
        pairs = d.chain({pair: 1 for pair in contents.items()})
        found = d.parts(american, other, pairs)
        self.assertEqual([found[0][1], *found[1:]], [0x100, [first + 160, None], [second, 0x140]])
        here = d.lookup(found)
        self.assertEqual([here(first + 4), here(first + 164), here(second + 8)], [first + 0x104, None, second + 0x148])

    def test_code(self):
        """lui, addiu, lw; and through gp. A function with another instruction says nothing."""
        def function(high, low, near, other=0):
            return [0x3C020000 | high, 0x24420000 | low, 0x8C430008, 0x8F840000 | near, 0x00000000 | other, 0x03E00008, 0]
        start = [0x3C040073, 0x24844070, 0x0080E02D]  # gp
        american = memory({START: start, START + 0x40: function(0x63, 0x0010, 0x8010), START + 0x80: function(0x63, 0x0050, 0x8010)})
        other = memory({START: [start[0], start[1] + 0x400, start[2]], START + 0x40: function(0x63, 0x0110, 0x8014), START + 0x80: function(0x63, 0x0150, 0x8014, 1)})
        found = d.from_code(american, other, [START + 0x40, START + 0x80], lambda address: address)
        self.assertEqual(found, {(0x00630010, 0x00630110): 1, (0x00630018, 0x00630118): 1, (0x0072C080, 0x0072C484): 1})

    def test_chain(self):
        """A pair that would go down again does not count, nor a lone one between two stretches that agree."""
        good = {(a, a + 100): 1 for a in range(1000, 1100, 4)}
        self.assertEqual(d.chain({**good, (1010, 5000): 3, (1050, 7): 1}), sorted(good))
        with_island = sorted([*good, (1050, 1152)])
        self.assertEqual(d.without_islands(with_island, {}), sorted(good))
        self.assertEqual(d.without_islands(with_island, {1050: 1152}), with_island)


if __name__ == "__main__":
    unittest.main()
