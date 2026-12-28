"""The comparison with the discs, its explanations and the texts of a release.  python -m unittest discover -s tools/tests"""
import contextlib
import hashlib
import io
import json
import random
import re
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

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
                     b'\0Tuesday\0Wednesday\0\0\0\0\0\0\0Thursday\0\0', b'esday\0Wednesday\0\0\0Thursday\0Fri', known_runs.room_effects()[64:128], b'etc/monkeybook/monkeytext.bin.sz\0\0\0\0', struct.pack('<20I', *range(3, 23))):
            self.assertIsNotNone(known_runs.explanation(data), data)

    def test_unknown(self):
        dice = random.Random(3)
        for data in (dice.randbytes(32), b'A line that somebody says in the game', 'Specter is here now'.encode('utf-16-le'), b'\0Tuesday\0Specter\0Wednesday\0Thursday\0', b'etc/monkeybook/monkeytext.bin.sz and what is in it', struct.pack('<12f', *(dice.random() for _ in range(12))),
                     known_runs.crc16_table()[:40] + b'\1\2\3\4'):
            self.assertIsNone(known_runs.explanation(data), data)

    def test_zlib(self):
        """The tables of zlib are calculated. Python's own zlib has the same check sum and the same fixed codes, so it can say whether they are right."""
        pieces = known_runs.ZLIB_PIECES
        crc = struct.pack('<256I', *(zlib.crc32(bytes([n])) ^ zlib.crc32(b'\0') for n in range(256)))
        self.assertIn(crc.strip(b'\0'), pieces)
        for data in (crc + bytes(4), crc[40:900], b'\0\0incorrect header check\0\0unknown compression method\0\0', b'tream error\0\0\0\0data error\0\0insuff',
                     struct.pack('<9H', 11, 4, 12, 3, 13, 2, 14, 1, 15) + b'\0' * 10 + b'invalid block type\0', b' Mark Adler \0\0\0\0' + struct.pack('<20H', *range(3, 11), 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59)):
            self.assertEqual(known_runs.explanation(data), known_runs.ZLIB, data)
        for data in (crc[:400] + b'\1\2\3\4' + crc[404:], b'\0incorrect header check\0Specter is here now\0data error\0', b'data error, says the monkey to the man'):
            self.assertIsNone(known_runs.explanation(data), data)

    def test_zlib_fixed_codes(self):
        """Every literal and every length goes through the table as Python's zlib reads it."""
        table = next(piece for piece in known_runs.ZLIB_PIECES if piece.startswith(b'\x60\7\0\0'))
        entries = [struct.unpack_from('<BBH', table + bytes(4), 4 * n) for n in range(512)]
        for look in range(512):
            op, bits, value = entries[look]
            if op & 0x60 or op & 16:
                continue
            stream = (3 | look % (1 << bits) << 3).to_bytes(4, 'little')  # last block, fixed codes, one literal, then the end code: 7 zeros
            self.assertEqual(zlib.decompressobj(-15).decompress(stream), bytes([value]))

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


def iso(files):
    """The image of a disc with these files in its first folder."""
    folder, at, contents = b'', 20, b''
    for name, data in files.items():
        name = name.encode() + b';1'
        length = 33 + len(name) + (len(name) + 1) % 2
        entry = struct.pack('<BBI4xI4x7xBBB4xB', length, 0, at, len(data), 0, 0, 0, len(name)) + name
        folder += entry.ljust(length, b'\0')
        contents += data.ljust(-(-len(data) // 2048) * 2048, b'\0')
        at += -(-len(data) // 2048)
    first = bytearray(b'\1CD001'.ljust(2048, b'\0'))
    first[158:162], first[166:170] = struct.pack('<I', 18), struct.pack('<I', 2048)
    return bytes(16 * 2048) + bytes(first) + bytes(2048) + folder.ljust(4096, b'\0') + contents


@unittest.skipUnless(disc_compare, 'needs numpy')
class AllDiscs(unittest.TestCase):
    """The three discs, small, and each with something that is on no other."""

    def setUp(self):
        dice = random.Random(4)
        self.programs = {disc: dice.randbytes(3000) for disc in release.DISCS}
        self.enterContext(mock.patch.object(release, 'DISCS', {disc: (version, hashlib.sha1(self.programs[disc]).hexdigest()) for disc, (version, _) in release.DISCS.items()}))
        self.enterContext(contextlib.redirect_stdout(io.StringIO()))
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.images = {}
        for disc, program in self.programs.items():
            self.images[disc] = self.folder / f'{disc} image.iso'
            self.images[disc].write_bytes(iso({'SYSTEM.CNF': b'BOOT2', disc: program}))

    def test_in_any_order(self):
        found = release.discs_among(reversed(self.images.values()))
        self.assertEqual(list(found.items()), list(self.images.items()))

    def refused(self, images, why):
        with self.assertRaisesRegex(release.Refused, why):
            release.discs_among(images)

    def test_all_are_needed(self):
        american, european, japanese = self.images.values()
        self.refused([american], 'Missing: the European and the Japanese one')
        self.refused([american, japanese], 'Missing: the European one')
        self.refused([american, european, american], 'two of the images are of the American disc')

    def test_another_disc(self):
        other = self.folder / 'other.iso'
        other.write_bytes(iso({'SLUS_123.45': b'another game'}))
        self.refused([other], 'is not one of the discs')
        other.write_bytes(iso({'SCES_536.42': b'from before the release'}))
        self.refused([other], 'is not that of the European version in the shops')

    def test_finds_what_is_on_any_of_them(self):
        report = self.folder / 'report.txt'
        release.look_for_disc({'a': random.Random(5).randbytes(4000)}, self.images, report)
        for disc, (version, _) in release.DISCS.items():
            program = self.programs[disc]
            piece = bytes([program[699] ^ 1]) + program[700:760] + bytes([program[760] ^ 1])  # what lies beside it is not on the disc
            with self.subTest(disc=disc), self.assertRaisesRegex(release.Refused, '1 runs of bytes'):
                release.look_for_disc({'a': piece}, self.images, report)
            its_part = report.read_text(encoding='utf-8').split(f'The {version} disc: ')[1].split(' disc: ')[0]
            self.assertIn('60 bytes at 1, on the disc at ' + disc, its_part)


class Images(unittest.TestCase):
    """The compiled games in the archive."""

    def setUp(self):
        self.files = {'ae3-port.exe': b'program'}
        for disc in release.DISCS:
            self.files[f'image/{disc}/game.elf'] = b'code for ' + disc.encode()
            self.files[f'image/{disc}/game.json'] = json.dumps({'version': disc, 'link': 'board', 'failed': {}, 'decompilation': 'd48c'}).encode()

    def refused(self, why, **changes):
        with self.assertRaisesRegex(release.Refused, why):
            release.look_at_images({**self.files, **changes.get('files', {})})

    def japanese(self, **changes):
        name = 'image/SCPS_150.96/game.json'
        return {name: json.dumps({**json.loads(self.files[name]), **changes}).encode()}

    def test_good(self):
        self.assertEqual(release.look_at_images(self.files), 'd48c')

    def test_hashes(self):
        with mock.patch.object(release.link, 'loaded', side_effect=lambda data: {'SCUS': 'e88f77ea53437cc8', 'SCES': 'd8ca1b82221c6815'}.get(data[9:13].decode(), 'f' * 16)):
            with self.assertRaisesRegex(release.Refused, 'for the Japanese disc has the hash f{16}, and '):
                release.look_at_hashes(self.files, trial=False)
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                release.look_at_hashes(self.files, trial=True)
            self.assertEqual(said.getvalue().count('For a trial only'), 1)

    def test_one_is_missing(self):
        for name in list(self.files)[1:]:
            data = self.files.pop(name)
            self.refused('is missing')
            self.files[name] = data

    def test_wrong_ones(self):
        self.refused('image/SCPS_150.96 holds the compiled game for SCUS_975.01', files=self.japanese(version='SCUS_975.01'))
        self.refused('is not a compiled game for playing', files=self.japanese(link='game'))
        self.refused('is not a compiled game for playing', files=self.japanese(failed={'a.c': 'does not compile'}))
        self.refused('from different commits', files=self.japanese(decompilation='1234'))
        self.refused('image/SCES_536.42 and image/SCUS_975.01 hold the same file', files={'image/SCES_536.42/game.elf': self.files['image/SCUS_975.01/game.elf']})
        self.refused('nothing runs with these compiled games: image/game.elf', files={'image/game.elf': b'as in 0.1.2'})

    def test_from_a_folder(self):
        with tempfile.TemporaryDirectory() as folder:
            for name, data in list(self.files.items())[1:]:
                (Path(folder) / name).parent.mkdir(parents=True, exist_ok=True)
                (Path(folder) / name).write_bytes(data)
            wanted = {name: data for name, data in self.files.items() if name != 'ae3-port.exe'}
            self.assertEqual(release.image_files(Path(folder, 'image')), wanted)
            Path(folder, 'image/SCES_536.42/game.json').unlink()
            with self.assertRaisesRegex(release.Refused, 'for the European disc is missing'):
                release.image_files(Path(folder, 'image'))

    def test_the_discs_are_those_of_the_program(self):
        """The launcher goes by the sums in the manifest, the program by its own."""
        source = (release.ROOT / 'runtime/program/which_disc.cpp').read_text(encoding='utf-8')
        self.assertEqual({sum_of_program for _, sum_of_program in release.DISCS.values()}, set(re.findall(r'"([0-9a-f]{40})"', source)))
        header = (release.ROOT / 'runtime/program/which_disc.h').read_text(encoding='utf-8')
        self.assertLessEqual({f'"{disc}"' for disc in release.DISCS}, set(re.findall(r'"S[A-Z]{3}_\d{3}\.\d\d"', header)))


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

    def test_accepts_every_disc(self):
        game, = self.content['inputs']
        self.assertEqual(game['check'], {'ids': [disc.replace('_', '-').replace('.', '') for disc in release.DISCS]})
        source = (release.ROOT / 'runtime/program/which_disc.cpp').read_text(encoding='utf-8')
        sizes = [int(size) for size in re.findall(r', (\d{10}), "[0-9a-f]{40}"', source)]
        self.assertEqual([dump['size'] for dump in game['dumps']], sizes)

    def test_another_program(self):
        self.content['start']['program'] = ['port.exe']
        self.refused('it starts another program')


if __name__ == '__main__':
    unittest.main()
