"""The comparison with the disc, its explanations and the texts of a release.  python -m unittest discover -s tools/tests"""
import json
import random
import struct
import sys
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import known_runs  # noqa: E402
import release  # noqa: E402

try:
    import disc_compare
except ImportError:  # no numpy: only the tests for the texts and the explanations run
    disc_compare = None


def common(mine, disc, least):
    """The slow way: all pieces of `mine` that are somewhere in `disc` and cannot be longer there, without those inside of others."""
    result, last = [], 0
    for start in range(len(mine)):
        end = start
        while end < len(mine) and mine[start:end + 1] in disc:
            end += 1
        if end - start >= least and end > last:
            result.append((start, end))
            last = end
    return result


def found(files, disc):
    work = disc_compare.Comparison(files)
    work.look_through(disc, str)
    return {name: [(r.start, r.end) for r in runs] for name, runs in work.runs().items()}


@unittest.skipUnless(disc_compare, 'needs numpy')
class Comparison(unittest.TestCase):
    def test_finds_every_run(self):
        dice, count = random.Random(1), 0
        for turn in range(40):
            values = [b'\0\0\0\0\0\0\1', bytes(range(256)), b'\0\1', b'\0\0\x80\x3f'][turn % 4]
            disc = bytes(dice.choice(values) for _ in range(3000))
            disc += bytes(dice.randrange(50, 200)) + bytes(dice.choice(values) for _ in range(500)) + b'\xff' * 60
            mine = b''
            for _ in range(12):
                start, size = dice.randrange(len(disc) - 90), dice.choice([8, 31, 32, 33, 40, 47, 48, 64, 90])
                mine += disc[start:start + size] + bytes(dice.randrange(256) for _ in range(dice.randrange(20)))
            with self.subTest(turn=turn):
                wanted = [(a, b) for a, b in common(mine, disc, 32) if mine[a + 8:b] != mine[a:b - 8]]  # what only repeats itself is counted and not looked for
                self.assertLessEqual(set(wanted), set(found([('a', mine)], disc)['a']))
                count += len(wanted)
        self.assertGreater(count, 150)

    def test_keeps_files_apart(self):
        piece = bytes(range(100, 140))
        runs = found([('a', b'x' + piece[:20]), ('b', piece[20:] + b'y'), ('c', piece)], b'z' * 7 + piece + b'q' * 90)
        self.assertEqual(runs, {'a': [], 'b': [], 'c': [(0, 40)]})

    def test_nothing_in_common(self):
        dice = random.Random(2)
        self.assertEqual(found([('a', dice.randbytes(5000))], dice.randbytes(50000)), {'a': []})


class Explanations(unittest.TestCase):
    def test_known(self):
        for data in (bytes(40), b'\0' * 20 + b'\7' + b'\0' * 30, bytes(range(40)), b'\0\1' * 30, b'\0' * 9 + known_runs.crc16_table()[2:] + b'\0' * 3,
                     b'\0Tuesday\0Wednesday\0\0\0\0\0\0\0Thursday\0\0', b'esday\0Wednesday\0\0\0Thursday\0Fri', known_runs.room_effects()[64:128], struct.pack('<20I', *range(3, 23))):
            self.assertIsNotNone(known_runs.explanation(data), data)

    def test_unknown(self):
        dice = random.Random(3)
        for data in (dice.randbytes(32), b'A line that somebody says in the game', 'Specter is here now'.encode('utf-16-le'), b'\0Tuesday\0Specter\0Wednesday\0Thursday\0', struct.pack('<12f', *(dice.random() for _ in range(12))),
                     known_runs.crc16_table()[:40] + b'\1\2\3\4'):
            self.assertIsNone(known_runs.explanation(data), data)

    def test_room_effects(self):
        self.assertEqual(len(known_runs.room_effects()) % 2, 0)
        self.assertGreater(len(known_runs.room_effects()), 500)


@unittest.skipUnless(disc_compare, 'needs numpy')
class Disc(unittest.TestCase):
    def test_packed_file(self):
        text = b'A text that is longer than it has to be, but not by much.' * 9
        pack = zlib.compressobj(9, zlib.DEFLATED, -15)
        self.assertEqual(disc_compare.unpacked(struct.pack('<I', len(text)) + pack.compress(text) + pack.flush()), text)
        with self.assertRaises(ValueError):
            disc_compare.unpacked(struct.pack('<I', 5) + zlib.compress(text)[2:-4])


class Texts(unittest.TestCase):
    def test_plain(self):
        page = '# A *title*\n\nWords with [a link](https://example.org/x), **bold** and `code`,\nand [another page](docs/x.md).\n\n- one\n- two\n  goes on\n\n| | State | |\n|---|---|---|\n| Boss | works | now |\n'
        self.assertEqual(release.plain(page), 'A title\n=======\n\nWords with a link (https://example.org/x), bold and code, and another page.\n\n- one\n- two goes on\n\n'
                                              'Boss\n    State: works\n    now\n')


class ForRecompLauncher(unittest.TestCase):
    """The file itself, against these parts of the settings as the program writes them. release.py compares it with all of them."""
    settings = ('; A note = nothing\n[game]\ndisc =\ncards = cards\ndate =\n\n[sound]\nvolume = 80 ; 0 to 100\nmute = no\n\n'
                '[picture]\nwidth = 960\nheight = 720\nfull_screen = no\nscale = auto\ncard =\nshow_speed = no\n\n[controllers]\nin_background = no\n')

    def setUp(self):
        self.content = json.loads((release.ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))

    def refused(self, why, settings=settings):
        with self.assertRaisesRegex(release.Refused, why):
            release.look_at_recomplauncher(self.content, settings)

    def test_fits(self):
        release.look_at_recomplauncher(self.content, self.settings)
        release.look_at_recomplauncher(self.content, self.settings.replace('\n', '\r\n'))

    def test_another_usual_value(self):
        self.refused('sound/volume is usually 70, not 80', self.settings.replace('80', '70'))

    def test_a_setting_that_is_gone(self):
        self.refused('there is no setting picture/scale', self.settings.replace('scale', 'size'))

    def test_every_place_that_names_a_setting(self):
        for more in ({'settings': [{'id': 'a', 'label': 'A', 'when': {'sound/none': '1'}}]}, {'settings': [{'id': 'a', 'label': 'A', 'slider': {'key': 'sound/none'}}]},
                     {'settings': [{'id': 'a', 'label': 'A', 'choices': [{'label': 'On', 'set': {'sound/none': '1'}}]}]}, {'config': [{'ensure': {'sound/none': '1'}}]}, {'config': [{'game_path': 'sound/none'}]}):
            self.content = {'start': {'program': ['ae3-port.exe']}, **more}
            self.refused('there is no setting sound/none')

    def test_another_program(self):
        self.content['start']['program'] = ['port.exe']
        self.refused('it starts another program')


if __name__ == '__main__':
    unittest.main()
