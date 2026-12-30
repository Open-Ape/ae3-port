"""The comparison with the discs, its explanations, the mods and the kit for makers of mods, and the texts of a release.  python -m unittest discover -s tools/tests"""
import contextlib
import datetime
import hashlib
import io
import json
import lzma
import random
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import known_runs  # noqa: E402
import release  # noqa: E402

if __package__:
    from .test_for_wine import program
else:  # unittest discover -s tools/tests
    from test_for_wine import program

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
                     b'\0Tuesday\0Wednesday\0\0\0\0\0\0\0Thursday\0\0', b'esday\0Wednesday\0\0\0Thursday\0Fri', known_runs.room_effects()[64:128], b'etc/monkeybook/monkeytext.bin.sz\0\0\0\0', struct.pack('<20I', *range(3, 23)),
                     b'\0void Animator::reservePostureArray(int)\0', b'*, unsigned int, MonkeyDB::ModeID)', b'ChipItemManagerEntity_onTouch\0\0', b'stage/seaside_a/placeholder.plc',
                     b'\0/sound/stream/mg\0\0\0\0/etc/font/\0\0/etc/langselect/\0\0', b'\0\0/stage/boss\0\0/stage/travel_\0/stage/sp', b'There is not enough space on the ',
                     struct.pack('>28H', *range(0x111, 0x12d)), struct.pack('>28H', *range(0xb9, 0xd5))[1:]):
            self.assertIsNotNone(known_runs.explanation(data), data)

    def test_unknown(self):
        dice = random.Random(3)
        for data in (dice.randbytes(32), b'A line that somebody says in the game', 'Specter is here now'.encode('utf-16-le'), b'\0Tuesday\0Specter\0Wednesday\0Thursday\0', b'etc/monkeybook/monkeytext.bin.sz and what is in it', struct.pack('<12f', *(dice.random() for _ in range(12))),
                     b'Press the (circle) button to jump over it', b'Monkeys, monkeys everywhere (and no net)', b'What a long night, Specter::the end is near', b'seaside::come and see it, void of monkeys',
                     b'\0/sound/stream/mg\0\0Specter is here now\0\0/etc/font/\0', b'There is not enough space on the moon for us',
                     known_runs.crc16_table()[:40] + b'\1\2\3\4', struct.pack('>20H', *range(40, 80, 2))):
            self.assertIsNone(known_runs.explanation(data), data)

    def test_numbers_and_padding(self):
        data = bytes.fromhex("01 6b 27 82 4a c9 72 84 d6 02 19 40 f0 05 ec 99")
        self.assertIsNone(known_runs.explanation(data.ljust(40, b'\0')))
        self.assertEqual(known_runs.explanation(data[:7] + bytes(25) + data[8:]), known_runs.PADDING)

    def explained(self, run, before='', behind=''):
        """What is said about a run in a string of a mod, and that nothing is said about it as a whole string or in any other file."""
        run, before, behind = (part if isinstance(part, bytes) else part.encode() for part in (run, before, behind))
        def inside(before, behind):
            file = b'code\0\0' + before + run + behind + b'\0\0\0'
            return known_runs.explanation(run, (file, set(), b'\0'), 6 + len(before))
        self.assertIsNone(inside(b'', b''), run)
        self.assertIsNone(known_runs.explanation(run), run)
        return inside(before, behind)

    def test_xml_attributes(self):
        for tag in ('<area bgm="s_23" se="none" frameskip="false" note="', '" alert="3" mood="quiet" active="false" anim="',
                    '<row label="abcdefghijklmnop" random="42"', '<row label="\u306d\u3053\u3068\u3044\u306c" name="rain" count="2"'):
            self.assertEqual(self.explained(tag, '<x a="1' if tag[0] == '"' else '', ' own="1"/>'), known_runs.XML_ATTRIBUTES)
        for other in ('<row label="abcdefghijklmnopq" random="42"', '<row label="short" random="42"/><row label="next"/>',
                      '<row flag="true" note="This is a longer sentence', 'I said "one" and she answered "two".',
                      b'<row name="invalid\0row" random="42"', b'<row name="invalid\xffrow" random="42"'):
            self.assertIsNone(self.explained(other, '', ' own="1"/>'), other)

    def test_a_few_words(self):
        # The two ends may cut through UTF-8 characters. A bad byte in the middle is not text.
        words = ''.join(chr(0x3041 + i) for i in range(40))
        self.assertEqual(self.explained(words[:15], words[15:30]), known_runs.SHORT_TEXT)  # exactly half
        for cut, run in ((b'', words[:15].encode()), (b'', words[1:15].encode() + words[15].encode()[:2]), (words[1].encode()[:1], words[1].encode()[1:] + words[2:16].encode()),
                         (b'', (words[:10] + '{abc|abcdef}').encode()), (b'', (words[:10] + '\n{abc\uff5cabc').encode())):
            self.assertEqual(self.explained(run, words[20:36].encode() + cut), known_runs.SHORT_TEXT, run)
            self.assertIsNone(self.explained(run, words[20:30].encode() + cut), run)  # more than half of the sentence
        for run in (words[:16].encode(), (words[:13] + '{abc|abcdef}').encode(), words[2:12].encode() + b'\xff' + words[12:15].encode(),
                    words[3:14].encode() + b'\0hi', words[1:13].encode() + b'\x01', b'A line that somebody says in the game',
                    b'Everything before a closing brace}'):  # a cut pronunciation guide can leave no letters to count
            self.assertIsNone(self.explained(run, words + words), run)

    def test_names_in_cheats(self):
        path = 'mods/cheats/source/cheats.cpp'
        obj = 'mods/cheats/code/cheats.o'
        for key in (b'quick_costume_type', b'quick_costume_flag', b'theater_flag'):
            run = key.ljust(32, b'\0')
            self.assertEqual(known_runs.explanation(run), known_runs.PADDING if len(key) < 16 else None)
            run += b'quick_costume_type'  # enough to check the names against the source
            names = known_runs.mod_names({path: (release.ROOT / path).read_bytes(), obj: run})
            self.assertEqual(known_runs.explanation(run, names[obj]), known_runs.MOD_NAMES)
            self.assertIsNone(known_runs.explanation(run, known_runs.mod_names({obj: run})[obj]))

    def test_mod_source(self):
        names = b'seaside_stairs_left\0\0sound/swimming01.wv\0'
        scene = b'i3r prio=1000 start=0 end=10000 anim_tex_layer_0=0'
        shape = b'i3c geom=stairs_base parent=stairs_base'
        words = b'Here is something that somebody said'
        source = b'"seaside_stairs_left", "sound/swimming01.wv", "' + scene + b'", "' + shape + b'", "' + words + b'"'
        for prefix in ('mods/', 'ae3-modkit/examples/'):
            obj, src = prefix + 'one/code/eu/a.o', prefix + 'one/source/b.h'
            def reason(run, full=None, path=obj):
                full = full or run
                files = {src: source, path: full}
                return known_runs.explanation(run, known_runs.mod_names(files).get(path), full.index(run))

            for run in (names, scene, shape, b'\0' + shape + b'\0\0' + names):
                self.assertEqual(reason(run), known_runs.MOD_NAMES)
                self.assertEqual(reason(run[3:-3], run), known_runs.MOD_NAMES)
            for run in (scene, shape):
                self.assertEqual(reason(run[2:-2], source, src), known_runs.MOD_NAMES)
            for run in (names[2:], names[:-4], words, scene + b' and a sentence', names + words):
                self.assertIsNone(reason(run))
            self.assertIsNone(reason(scene, scene + b' and a sentence'))
            self.assertIsNone(reason(names, path=prefix + 'two/code/a.o'))
            self.assertIsNone(reason(names, path=prefix + 'one/files/data.txt'))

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
            self.files[f'image/{disc}/moments.o'] = b'the same for each disc'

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
        self.refused('does not name a commit', files=self.japanese(decompilation=None))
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


class Kit(unittest.TestCase):
    """The kit for makers of mods, and the port's own mods, which are made with it."""

    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.images = {f'image/{disc}/game.elf': disc.encode() for disc in release.DISCS}
        for disc in release.DISCS:
            self.write_facts(disc, image=f'hash of {disc}')
        self.enterContext(mock.patch.object(release.link, 'loaded', side_effect=lambda data: f'hash of {data.decode()}'))
        self.made = self.enterContext(mock.patch.object(release.make_modkit, 'files', side_effect=lambda images, decomp, version: {'README.md': version.encode()}))

    def write_facts(self, disc, **changes):
        (self.folder / disc).mkdir(exist_ok=True)
        (self.folder / disc / 'facts.json.xz').write_bytes(lzma.compress(json.dumps({'format': 1, 'version': disc, **changes}).encode()))

    def files(self):
        return release.kit_files(self.folder, self.images, Path('decomp'), '9.8.7')

    def test_good(self):
        self.assertEqual(self.files(), {'README.md': b'9.8.7'})
        self.made.assert_called_once_with({disc: self.folder / disc for disc in release.DISCS}, Path('decomp'), '9.8.7')

    def test_facts_about_another_game(self):
        self.write_facts('SCES_536.42', image='another one')
        with self.assertRaisesRegex(release.Refused, 'SCES_536.42.facts.json.xz is about another compiled game than the one beside it'):
            self.files()

    def test_no_facts(self):
        (self.folder / 'SCPS_150.96/facts.json.xz').unlink()
        with self.assertRaisesRegex(release.Refused, 'the kit for makers of mods needs .*SCPS_150.96.facts.json.xz, and it is not there'):
            self.files()

    def test_mods_are_made_with_it(self):
        def own_mods(kit, target):
            self.assertEqual((kit / 'modkit/a.txt').read_bytes(), b'a')
            (target / 'one/code').mkdir(parents=True)
            (target / 'one/mod.json').write_bytes(b'{}')
            (target / 'one/code/a.o').write_bytes(b'object')
        with mock.patch.object(release.make_modkit, 'own_mods', side_effect=own_mods):
            self.assertEqual(release.mod_files({'modkit/a.txt': b'a'}), {'mods/one/code/a.o': b'object', 'mods/one/mod.json': b'{}'})


class Ignored(unittest.TestCase):
    def test_files_that_git_ignores(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        subprocess.run(['git', 'init', '-q', str(root)], check=True)
        (root / '.gitignore').write_bytes((release.ROOT / '.gitignore').read_bytes())
        for name in ('mods/one/mod.json', 'mods/one/code/a.o', 'tools/modkit/__pycache__/kit.pyc', 'tools/modkit/cache/x.bin'):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(b'x')
        with mock.patch.object(release, 'ROOT', root):
            release.look_for_ignored_files()  # what somebody has built is not packed
            for name in ('mods/one/old.bin', 'tools/modkit/SCUS_975.01.txt', 'mods/one/cache/old.bin'):
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(b'x')
                with self.assertRaisesRegex(release.Refused, 'git ignores these files.*' + name):
                    release.look_for_ignored_files()
                (root / name).unlink()


def report_header(region):
    return {'format': 1, 'port': '0.1.4', 'interface': 0, 'disc': region, 'compared': True, 'cards': 'cards', 'says': []}


class Mods(unittest.TestCase):
    """The program in the archive says what it thinks of the mods beside it. Here a list of answers stands in its place."""
    files = {'ae3-port.exe': b'program', 'manifest.json': b'{"version":"0.1.4"}', 'mods/one/mod.json': b'{}', 'mods/two/mod.json': b'{}',
             'mods/list.json': b'{"format":1,"mods":[{"id":"one","on":false},{"id":"two","on":false}]}'}
    discs = {'SCUS_975.01': Path('american.iso'), 'SCPS_150.96': Path('japanese.iso')}

    def look(self, american, japanese):
        """american, japanese: {id: (state, why)} of the port's own mods"""
        answers = {'american.iso': american, 'japanese.iso': japanese}

        def run(command, **_):
            self.assertEqual(sorted(path.name for path in Path(command[0]).parent.iterdir()), ['ae3-port.exe', 'manifest.json', 'mods'])
            image = command[command.index('--disc') + 1]
            its, region = answers[image], {'american.iso': 'us', 'japanese.iso': 'jp'}[image]
            entries = [report_header(region)]
            entries.extend({'id': id_, 'from': 'port', 'state': state, 'why': why, 'says': ['It says why.']} for id_, (state, why) in its.items())
            return subprocess.CompletedProcess(command, 0, '\n'.join(map(json.dumps, entries)).encode())
        with mock.patch.object(release.subprocess, 'run', side_effect=run), mock.patch.object(release.make_modkit, 'PLAYER_MODS', ('one', 'two')):
            release.look_at_mods(self.files, self.discs)

    def test_good(self):
        fits = ('fits', None)
        self.look({'one': fits, 'two': fits}, {'one': fits, 'two': fits})

    def test_first_start(self):
        fits = ('fits', None)
        answer = {'one': fits, 'two': fits}
        with self.assertRaisesRegex(release.Refused, 'order'):
            self.look({'two': fits, 'one': fits}, answer)
        with mock.patch.dict(self.files, {'mods/list.json': self.files['mods/list.json'].replace(b'false', b'true')}):
            with self.assertRaisesRegex(release.Refused, 'off'):
                self.look(answer, answer)

    def test_wrong(self):
        fits, for_another_disc, broken = ('fits', None), ('left out', 'disc'), ('left out', 'broken')
        for american, japanese, why in (({'one': fits}, {'one': fits}, 'the archive has the mods one, two, and the program sees others'),
                                        ({'one': fits, 'two': fits}, {'one': fits, 'two': broken}, 'the mod two does not run with the Japanese disc: It says why.'),
                                        ({'one': fits, 'two': fits}, {'one': fits, 'two': for_another_disc}, 'the mod two does not run with the Japanese disc: It says why.')):
            with self.subTest(why), self.assertRaisesRegex(release.Refused, why):
                self.look(american, japanese)


class Archives(unittest.TestCase):
    """What is written, and what --check says to an archive that somebody else has made."""

    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(contextlib.redirect_stdout(io.StringIO()))
        self.enterContext(mock.patch.object(release, 'ROOT', self.folder))
        self.commit = 'a' * 40
        (self.folder / 'version.txt').write_bytes(b'0.1.4\n')
        (self.folder / 'decomp.lock').write_text(json.dumps({'commit': self.commit}))
        self.images = {'SCUS_975.01': 'us.iso', 'SCES_536.42': 'eu.iso', 'SCPS_150.96': 'jp.iso'}
        self.enterContext(mock.patch.object(release, 'discs_among', return_value=self.images))
        self.mods = self.enterContext(mock.patch.object(release, 'look_at_mods', wraps=release.look_at_mods))
        self.compared = self.enterContext(mock.patch.object(release, 'look_for_disc', return_value=['compared']))
        self.started = self.enterContext(mock.patch.object(release.subprocess, 'run', side_effect=self.answer))
        self.headers = {image: json.dumps(report_header(Path(image).stem)) for image in self.images.values()}
        windows = program()
        self.files = {'ae3-port.exe': windows, release.for_wine.NAME: release.for_wine.for_wine(windows),
                      'mods/list.json': json.dumps(release.make_modkit.first_list()).encode()}
        for mod in release.make_modkit.PLAYER_MODS:
            self.files[f'mods/{mod}/mod.json'] = json.dumps({'format': 1, 'id': mod, 'name': mod, 'version': '1.0.0', 'game': 'ape-escape-3'}).encode()
        self.kit = {'README.md': b'guide', 'modkit/version.txt': b'0.1.4\n'}
        self.discs = [sum_of_program for _, sum_of_program in release.DISCS.values()]
        for disc in self.images:
            # A single loadable segment per disc. Compute its expected hash independently of link.loaded.
            data = disc.encode()
            header = struct.pack('<16s2H5I6H', b'\x7fELF\1\1\1', 2, 62, 1, 0, 52, 0, 0, 52, 32, 1, 0, 0, 0)
            segment = struct.pack('<8I', 1, 84, 0x100000, 0, len(data), len(data), 5, 1)
            self.files[f'image/{disc}/game.elf'] = header + segment + data
            self.files[f'image/{disc}/game.json'] = json.dumps({'version': disc, 'link': 'board', 'failed': {}, 'decompilation': self.commit}).encode()
            self.files[f'image/{disc}/moments.o'] = b'moments'
            image = hashlib.sha256(struct.pack('<II', 0x100000, len(data)) + data).hexdigest()[:16]
            facts = {'format': 1, 'version': disc, 'commit': self.commit, 'image': image}
            self.kit[f'modkit/facts/{disc}.json.xz'] = lzma.compress(json.dumps(facts).encode())

    def answer(self, command, **_):
        self.assertEqual(command[-2:], ['--check-mods', 'json'])
        header = self.headers[command[command.index('--disc') + 1]]
        entries = [json.dumps({'id': mod, 'from': 'port', 'state': 'fits', 'says': []}) for mod in release.make_modkit.PLAYER_MODS]
        lines = entries if header is None else [header, *entries]
        return subprocess.CompletedProcess(command, 0, ('\r\n'.join(lines) + '\r\n').encode())

    def write(self, *, outside=None, player='ae3-port-0.1.4-windows-x64.zip', **changes):
        """Write both archives afresh so even mismatched contents have correct sizes and hashes."""
        date = datetime.date(2026, 12, 27)
        sums = [{'path': name, 'size': len(data), 'sha256': release.sha256(data)} for name, data in sorted(self.files.items())]
        lists = {'format': 1, 'name': 'ae3-port', 'version': '0.1.4', 'date': str(date), 'source': 'https://github.com/Open-Ape/ae3-port/tree/v0.1.4',
                 'program': 'ae3-port.exe', 'discs': self.discs, 'files': sums, **changes}
        archive = self.folder / player
        beside = {**lists, **(outside or {})}
        kit = self.folder / f'ae3-modkit-{beside["version"]}.zip'
        about = {'archive': release.pack(archive, {**self.files, 'manifest.json': json.dumps(lists).encode()}, date),
                 'kit': release.pack(kit, self.kit, date)}
        archive.with_suffix('.json').write_text(json.dumps({**about, **beside}))
        return archive

    def check(self, archive, private=()):
        release.check(mock.Mock(disc=list(self.images.values()), check=archive, private=private))

    def refused(self, archive, why, private=()):
        with self.assertRaisesRegex(release.Refused, why) as caught:
            self.check(archive, private)
        self.mods.assert_not_called()
        self.started.assert_not_called()
        return str(caught.exception)

    def test_the_same_files_give_the_same_bytes(self):
        names = [self.folder / f'{n}.zip' for n in range(3)]
        first, second, other_day = (release.pack(name, files, datetime.date(2026, 12, day)) for name, files, day in
                                    ((names[0], self.files, 27), (names[1], dict(reversed(self.files.items())), 27), (names[2], self.files, 28)))
        self.assertEqual(names[0].read_bytes(), names[1].read_bytes())
        self.assertNotEqual(names[0].read_bytes(), names[2].read_bytes())
        self.assertEqual((first['name'], first['size'], first['sha256']), ('0.zip', len(names[0].read_bytes()), second['sha256']))
        self.assertEqual(release.unpacked(names[0]), self.files)

    def test_good(self):
        """The kit is compared with the discs as well, and what is packed in it once more unpacked."""
        self.check(self.write())
        self.assertEqual(self.mods.call_args.args[0].keys(), {*self.files, 'manifest.json'})
        self.assertEqual([call.args[0][-3] for call in self.started.call_args_list], ['us.iso', 'eu.iso', 'jp.iso'])
        everything = self.compared.call_args.args[0]
        expected = {f'ae3-modkit/{name}': data for name, data in self.kit.items()}
        for disc in self.images:
            facts = f'ae3-modkit/modkit/facts/{disc}.json.xz'
            expected[f'{facts}, unpacked'] = lzma.decompress(expected[facts])
        self.assertEqual(everything.keys(), {*self.files, 'manifest.json', *expected})
        for name, data in expected.items():
            self.assertEqual(everything[name], data)

    def test_region_report(self):
        """All the mods fit in the right order, but the second comparison did not run as promised."""
        archive = self.write()
        header = report_header('eu')
        for change in ({'format': 2}, {'format': True}, {'port': '0.1.3'}, {'disc': ''}, {'disc': 'us'}, {'disc': 'SCES_536.42'},
                       {'compared': False}, {'compared': 1}, {'compared': 'true'}, {'says': ['The list cannot be read.']}):
            with self.subTest(change), self.assertRaisesRegex(release.Refused, 'European disc'):
                self.headers['eu.iso'] = json.dumps({**header, **change})
                self.check(archive)
        for key in header:
            with self.subTest(missing=key), self.assertRaisesRegex(release.Refused, 'European disc'):
                self.headers['eu.iso'] = json.dumps({k: v for k, v in header.items() if k != key})
                self.check(archive)
        for bad in (None, '', '{', 'null', '[]'):
            with self.subTest(header=bad), self.assertRaisesRegex(release.Refused, 'European disc'):
                self.headers['eu.iso'] = bad
                self.check(archive)

    def test_sidecar_must_describe_this_player(self):
        for change in ({'date': '2026-12-26'}, {'source': 'another tag'}, {'program': 'other.exe'}, {'files': []}, {'extra': 1}):
            with self.subTest(change):
                self.refused(self.write(outside=change), 'does not agree with manifest.json')
        self.refused(self.write(version='0.1.3', outside={'version': '0.1.4'}), 'does not agree with manifest.json')
        self.refused(self.write(player='other.zip'), 'version.txt')
        self.kit['modkit/version.txt'] = b'0.1.5\n'
        self.refused(self.write(outside={'version': '0.1.5'}), 'version.txt')

    def test_wrong_kit_version(self):
        self.kit['modkit/version.txt'] = b'0.1.3\n'
        self.refused(self.write(), 'modkit/version.txt')
        del self.kit['modkit/version.txt']
        self.refused(self.write(), 'modkit/version.txt')

    def test_missing_or_stale_facts(self):
        with mock.patch.dict(self.kit, {'modkit/version.txt': b'0.1.4\n'}, clear=True):
            self.refused(self.write(), 'missing modkit/facts/')
        for disc in self.images:
            name = f'modkit/facts/{disc}.json.xz'
            packed = self.kit.pop(name)
            facts = json.loads(lzma.decompress(packed))
            with self.subTest(missing=disc):
                self.refused(self.write(), 'missing ' + name)
            for change in ({'format': 2}, {'format': True}, {'version': 'another disc'}, {'commit': 'b' * 40}, {'image': '0' * 16}):
                with self.subTest(disc=disc, change=change):
                    self.kit[name] = lzma.compress(json.dumps({**facts, **change}).encode())
                    self.refused(self.write(), name + ' does not describe')
            self.kit[name] = packed

    def test_changed_game_with_unchanged_kit(self):
        image = 'image/SCPS_150.96/game.elf'
        self.files[image] = self.files[image][:-1] + b'x'
        self.refused(self.write(), 'SCPS_150.96.json.xz does not describe')

    def test_bad_facts(self):
        name = 'modkit/facts/SCES_536.42.json.xz'
        for bad, why in ((b'broken', 'cannot be unpacked'), (lzma.compress(b'{'), 'cannot read'), (lzma.compress(b'{}'), 'does not describe')):
            with self.subTest(why):
                self.kit[name] = bad
                self.refused(self.write(), why)

    def test_matching_kit_and_player_from_another_commit(self):
        (self.folder / 'decomp.lock').write_text(json.dumps({'commit': 'b' * 40}))
        self.refused(self.write(), 'decomp.lock names')

    def test_names(self):
        for name in ('../out.txt', 'a/../../out.txt', '/out.txt', 'c:/out.txt', 'a\\out.txt', 'a//b', 'a./b', 'nul:', 'AE3-port.exe'):
            path = self.folder / 'names.zip'
            with zipfile.ZipFile(path, 'w') as archive:
                archive.writestr('ae3-port.exe', b'the first')
                entry = zipfile.ZipInfo('x')
                entry.filename = name  # ZipInfo would make a / of each \
                archive.writestr(entry, b'the second')
            with self.subTest(name), self.assertRaisesRegex(release.Refused, 'twice' if name == 'AE3-port.exe' else 'does not belong into an archive'):
                release.unpacked(path)

    def test_the_program_starts_last(self):
        """Nothing of a stranger's archive runs before everything else has been looked at."""
        self.compared.side_effect = release.Refused('has bytes of the disc')
        self.refused(self.write(), 'has bytes of the disc')
        self.mods.assert_not_called()

    def test_another_program_for_proton(self):
        self.files[release.for_wine.NAME] = self.files['ae3-port.exe']
        self.refused(self.write(), 'is not what tools/for_wine.py makes')

    def test_where_it_was_made(self):
        for folder in (release.ROOT, Path.home()):
            for text in (str(folder), folder.as_posix(), json.dumps(str(folder))):
                with self.subTest(text):
                    self.kit['modkit/facts/SCUS_975.01.json.xz'] = lzma.compress(text.encode())
                    self.refused(self.write(), 'SCUS_975.01.json.xz, unpacked has ')

    def test_private_names_and_text_are_not_repeated(self):
        marker = 'PrivateMarker'
        for name, data in (('modkit/decompilation/include/PRIVATEMARKER.h', b'int n;'), ('guide', marker.encode()), ('wide', marker.encode('utf-16-le'))):
            with self.subTest(name), mock.patch.dict(self.kit, {name: data}):
                message = self.refused(self.write(), 'private text', [marker])
                self.assertNotIn(marker.lower(), message.lower())

    def test_another_file(self):
        archive = self.write()
        kit = self.folder / 'ae3-modkit-0.1.4.zip'
        for path in (archive, kit):
            data = path.read_bytes()
            path.write_bytes(data + b'x')
            self.refused(archive, f'windows-x64.json is about another file than this {path.name}')
            path.write_bytes(data)
        kit.unlink()
        with self.assertRaises(FileNotFoundError):
            self.check(archive)

    def test_lists(self):
        self.refused(self.write(program='other.exe'), 'does not describe this release')
        self.refused(self.write(date='not a date'), 'no valid release date')
        self.refused(self.write(files=[]), 'the files are not those that manifest.json in it lists')
        self.refused(self.write(discs=self.discs[:2]), 'manifest.json in it promises other discs than those that the port runs with')


class Texts(unittest.TestCase):
    def test_plain(self):
        page = '# A *title*\n\nWords with [a link](https://example.org/x), **bold** and `code`,\nand [another page](docs/x.md).\n\n- one\n- two\n  goes on\n\n| | State | |\n|---|---|---|\n| Boss | works | now |\n'
        self.assertEqual(release.plain(page), 'A title\n=======\n\nWords with a link (https://example.org/x), bold and code, and another page.\n\n- one\n- two goes on\n\n'
                                              'Boss\n    State: works\n    now\n')


class ForRecompLauncher(unittest.TestCase):
    """The file itself, against these parts of the settings as the program writes them. release.py compares it with all of them."""
    settings = ('; A note = nothing\n[game]\ndisc =\ncards = cards\ndate =\n\n[sound]\nvolume = 80 ; 0 to 100\nmute = no\n\n'
                '[picture]\nwidth = 960\nheight = 720\nfull_screen = no\nscale = auto\ncard =\nshow_speed = no\n'
                'fps = 60\nsee_farther = no\nslanted = no\n\n[controllers]\nin_background = no\n')

    def setUp(self):
        self.content = json.loads((release.ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))

    def refused(self, why, settings=settings):
        with self.assertRaisesRegex(release.Refused, why):
            release.look_at_recomplauncher(self.content, settings)

    def test_fits(self):
        self.assertEqual(set(self.content['exit_codes']), {'1', '2', '3', '4', '5'})
        release.look_at_recomplauncher(self.content, self.settings)
        release.look_at_recomplauncher(self.content, self.settings.replace('\n', '\r\n'))

    def test_another_usual_value(self):
        self.refused('sound/volume is usually 70, not 80', self.settings.replace('80', '70'))

    def test_picture_choices(self):
        source = (release.ROOT / 'platform/settings.h').read_text(encoding='utf-8')
        rates = re.search(r'frame_rates\[\]\{([^}]+)\}', source)[1]
        for name, values in [('fps', re.findall(r'"([^"]+)"', rates)), ('see_farther', ['no', 'yes']), ('slanted', ['no', 'yes'])]:
            with self.subTest(name=name):
                key = 'picture/' + name
                setting, = [entry for entry in self.content['settings'] if key in entry.get('defaults', {})]
                self.assertEqual([choice['set'] for choice in setting['choices']], [{key: value} for value in values])
                self.assertIn(setting['defaults'][key], values)

    def test_keeps_menu_changes(self):
        # Defaults describe missing keys. Play must leave choices made in F1 alone.
        self.assertEqual(self.content['config'], [{'id': 'main', 'format': 'ini', 'file': [{'path': '{data}/ae3-port.ini'}]}])
        self.assertEqual(self.content['start']['args'], ['--settings', '{data}/ae3-port.ini', '--disc', '{input:game}'])
        detail, = [s for s in self.content['settings'] if s['id'] == 'scale']
        self.assertEqual(detail['label'], 'Detail')
        self.assertEqual(detail['choices'], [{'label': 'Auto', 'set': {'picture/scale': 'auto'}}] +
                         [{'label': f'{level}x', 'set': {'picture/scale': str(level)}} for level in range(1, 9)])

    def test_opens_the_players_mods(self):
        self.assertNotIn('mods', self.content)  # no mod store
        self.assertEqual(self.content['folders']['mods'], [{'path': '{data}/mods'}])
        buttons = [a for a in self.content['actions'] if a.get('open') == 'mods']
        self.assertEqual(len(buttons), 1)
        self.assertNotIn('clear', buttons[0])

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

    def test_every_folder_with_saves(self):
        """The other launcher copies and keeps only what stands here, and players copy what their text names. The names are those of the program."""
        source = (release.ROOT / 'runtime/mods/cards.cpp').read_text(encoding='utf-8')
        words, = re.findall(r'cards_with_mods\(.*beside\(cards, L"([^"]+)"\)', source)
        self.assertEqual(self.content['saves'], ['{data}/cards', '{data}/cards' + words])  # in this order: copies are matched by position
        text = ' '.join((release.ROOT / 'docs/README-for-players.txt').read_text(encoding='utf-8').split())
        self.assertEqual(text[text.index(' SAVES '):].count(f'"cards{words}"'), 2)  # for a copy, and for a new version

    def test_another_program(self):
        self.content['start']['program'] = ['port.exe']
        self.refused('it starts another program')


if __name__ == '__main__':
    unittest.main()
