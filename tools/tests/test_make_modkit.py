"""How the kit for makers of mods is put together, with a small repository and a small decompilation. tools/modkit/tests has a test of the finished kit."""
import json
import lzma
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import make_modkit  # noqa: E402

BUILD = make_modkit.build
COMMIT = 'c0' * 20
REPOSITORY = {
    'LICENSE': 'the license',
    'decomp.lock': json.dumps({'repository': 'https://example.org/decomp', 'commit': COMMIT}),
    'docs/mods/README.md': 'See [this](FORMATS.md#7-textures), [the header](../../tools/modkit/include/ae3_mod.h), [examples](../../mods/one/mod.json), [below](#chapter), '
                           '[our page](https://example.org/x) and [the program](../../runtime/README.md#options). Their code is in `mods\\one`.\n',
    'docs/mods/FORMATS.md': '[Examples](examples/README.md), [mods](../../mods/), [the kit](../../tools/modkit/README.md)\n',
    'mods/README.md': '[one](one/), [two](two/README.md), [the guide](../docs/mods/README.md#two), [the header](../tools/modkit/include/ae3_mod.h) and [the port](../runtime/)\n',
    'game/fixes/names.txt': 'names', 'game/files-of-discs.json.xz': 'files', 'game/shim/ee.h': 'shim',
    'mods/one/mod.json': '{}', 'mods/one/source/a.c': 'source', 'mods/one/code/a.o': 'built by somebody', 'mods/two/mod.json': '{}', 'mods/two/data/code/x.txt': 'data',
    'tools/gamebuild/build.py': 'build', 'tools/gamebuild/README.md': 'not for makers', 'tools/gamebuild/tests/test_build.py': 'not for makers',
    'tools/modkit/__main__.py': 'kit', 'tools/modkit/include/ae3_mod.h': 'header', 'tools/modkit/tests/made_up.py': 'not for makers',
    'tools/modkit/README.md': 'not for makers', 'mods/two/README.md': 'about it',
    'tools/modkit/__pycache__/kit.pyc': 'rubbish', 'tools/modkit/what-scripts-say/mod.json': '{}',
}
HEADER = '#ifndef {0}\n#define {0}\n{1}void something(int);\n#endif\n'
DECOMPILATION = {
    'LICENSE': 'its license',
    'config/symbol_addrs.txt': 'symbols', 'config/cpp_symbols_us.txt': 'names', 'config/a.map.txt': 'map', 'config/splat.yaml': 'not for makers',
    'include/common.h': HEADER.format('COMMON_H', ''),
    'include/game/player.h': HEADER.format('PLAYER_H', '#include "common.h"\n'),
    'include/game/list.h': HEADER.format('LIST_H', '#include <vector>\n'),
    'include/game/lists.h': HEADER.format('LISTS_H', '#include "game/list.h"\n'),
    'include/game/all_lists.h': HEADER.format('ALL_LISTS_H', '#include "common.h"\n  #  include "game/lists.h"\n'),
    'include/libc/stddef.h': HEADER.format('STDDEF_H', '#include "common.h"\ntypedef int wchar_t;\n'),
    'include/gcc/limits.h': 'a library', 'include/macro.inc': 'for the assembler', 'include/notes.txt': 'notes',
}


def write(folder, contents):
    for name, text in contents.items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(text.encode())


class Kit(unittest.TestCase):
    def setUp(self):
        folder = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.root, self.decomp, self.images = folder / 'repository', folder / 'decomp', folder / 'images'
        write(self.root, REPOSITORY)
        write(self.decomp, DECOMPILATION)
        for disc in make_modkit.DISCS:
            self.write_facts(disc)
        self.enterContext(mock.patch.object(make_modkit, 'ROOT', self.root))
        self.enterContext(mock.patch.object(make_modkit, 'PLAYER_MODS', ('two', 'one')))
        self.built = []
        self.enterContext(mock.patch.object(make_modkit, 'build', side_effect=self.build))

    def build(self, kit, mod):
        """In place of the compiler."""
        self.assertTrue((kit / 'modkit/__main__.py').is_file())
        self.assertFalse((mod / 'code').exists())
        self.built.append(mod.name)
        write(mod, {'code/a.o': 'built'})

    def write_facts(self, disc, **changes):
        (self.images / disc).mkdir(parents=True, exist_ok=True)
        (self.images / disc / 'facts.json.xz').write_bytes(lzma.compress(json.dumps({'format': 1, 'version': disc, 'commit': COMMIT, **changes}).encode()))

    def files(self):
        return make_modkit.files({disc: self.images / disc for disc in make_modkit.DISCS}, self.decomp, '9.8.7')

    def test_what_is_in_it(self):
        found = self.files()
        self.assertEqual(sorted(found), sorted([
            'README.md', 'FORMATS.md', 'LICENSE.txt', 'examples/README.md', 'examples/one/mod.json', 'examples/one/source/a.c',
            'examples/two/mod.json', 'examples/two/README.md', 'examples/two/data/code/x.txt',
            'modkit/__main__.py', 'modkit/version.txt', 'modkit/files-of-discs.json.xz', 'modkit/include/ae3_mod.h', 'modkit/what-scripts-say/mod.json', 'modkit/what-scripts-say/code/a.o',
            'modkit/tools/gamebuild/build.py', 'modkit/game/shim/ee.h', 'modkit/game/fixes/names.txt', *(f'modkit/facts/{disc}.json.xz' for disc in make_modkit.DISCS),
            'modkit/decompilation/README.txt', 'modkit/decompilation/LICENSE.txt', 'modkit/decompilation/include/common.h', 'modkit/decompilation/include/game/player.h',
            'modkit/decompilation/include/libc/stddef.h', 'modkit/decompilation/config/symbol_addrs.txt', 'modkit/decompilation/config/cpp_symbols_us.txt', 'modkit/decompilation/config/a.map.txt']))
        self.assertEqual(self.built, ['what-scripts-say'])
        self.assertEqual(found['modkit/version.txt'], b'9.8.7\n')
        self.assertIn(COMMIT.encode(), found['modkit/decompilation/README.txt'])

    def test_facts_of_another_build(self):
        self.write_facts('SCES_536.42', commit='d1' * 20)
        with self.assertRaisesRegex(SystemExit, f'is about SCES_536.42 from the commit {"d1" * 20}, and decomp.lock names {COMMIT}: build the compiled games anew'):
            self.files()
        self.write_facts('SCES_536.42', version='SCUS_975.01')
        with self.assertRaisesRegex(SystemExit, 'is about SCUS_975.01'):
            self.files()

    def test_links(self):
        """What is in the kit is found there, and everything else on the page of the release."""
        found = self.files()
        self.assertEqual(found['README.md'].decode(),
                         'See [this](FORMATS.md#7-textures), [the header](modkit/include/ae3_mod.h), [examples](examples/one/mod.json), [below](#chapter), [our page](https://example.org/x) '
                         'and [the program](https://github.com/Open-Ape/ae3-port/blob/v9.8.7/runtime/README.md#options). Their code is in `mods\\one`.\n')
        self.assertEqual(found['FORMATS.md'].decode(), '[Examples](https://github.com/Open-Ape/ae3-port/blob/v9.8.7/docs/mods/examples/README.md), [mods](examples/), '
                                                       '[the kit](https://github.com/Open-Ape/ae3-port/blob/v9.8.7/tools/modkit/README.md)\n')
        self.assertEqual(found['examples/README.md'].decode(), '[one](one/), [two](two/README.md), [the guide](../README.md#two), [the header](../modkit/include/ae3_mod.h) '
                                                               'and [the port](https://github.com/Open-Ape/ae3-port/blob/v9.8.7/runtime/)\n')

    def test_header_for_both_languages(self):
        found = make_modkit.headers(self.decomp)
        self.assertEqual(sorted(found), ['common.h', 'game/player.h', 'libc/stddef.h'])
        self.assertEqual(found['common.h'], DECOMPILATION['include/common.h'])
        self.assertEqual(found['libc/stddef.h'], '#ifndef STDDEF_H\n#define STDDEF_H\n#include "common.h"\n#ifdef __cplusplus\nextern "C" {\n#endif\n'
                                                 '#ifndef __cplusplus\ntypedef int wchar_t;\n#endif\nvoid something(int);\n#ifdef __cplusplus\n}\n#endif\n#endif\n')

    def test_a_newer_kit(self):
        """What an older one has left goes, and what a maker has made stays."""
        kit = self.root.parent / 'kit'
        write(kit, {'modkit/old.py': 'old', 'examples/old/mod.json': 'old', 'mods/mine/mod.json': 'mine', 'modkit.ini': 'mine'})
        make_modkit.write(kit, {'modkit/new.py': b'new', 'README.md': b'new'})
        self.assertEqual({path.relative_to(kit).as_posix() for path in kit.rglob('*') if path.is_file()}, {'modkit/new.py', 'README.md', 'mods/mine/mod.json', 'modkit.ini'})

    def test_own_mods(self):
        """Program code that somebody has built in the repository is never taken, and data in a folder of that name is no program code."""
        kit, mods = self.root.parent / 'kit', self.root.parent / 'mods'
        write(kit, {'modkit/__main__.py': 'kit'})
        write(self.root, {'mods/example/mod.json': '{}', 'mods/example/source/a.c': 'for the maker'})
        make_modkit.own_mods(kit, mods)
        self.assertEqual(json.loads((mods / 'list.json').read_bytes()),
                         {'format': 1, 'mods': [{'id': 'two', 'on': False}, {'id': 'one', 'on': False}]})
        self.assertEqual(self.names(mods), {'list.json', 'one/mod.json', 'one/source/a.c', 'one/code/a.o', 'two/mod.json', 'two/README.md', 'two/data/code/x.txt'})
        self.assertEqual((self.built, (mods / 'one/code/a.o').read_text()), (['one'], 'built'))

    def names(self, folder):
        return {path.relative_to(folder).as_posix() for path in folder.rglob('*') if path.is_file()}

    def test_own_mods_where_somebody_plays(self):
        """build.py makes them in the folder that people start the port from. Only the port's own mods are made anew."""
        kit, mods = self.root.parent / 'kit', self.root.parent / 'mods'
        write(kit, {'modkit/__main__.py': 'kit'})
        write(mods, {'mine/mod.json': 'mine', 'list.json': 'what the player has switched on', 'one/old.txt': 'old'})
        before = self.names(mods)
        with mock.patch.object(make_modkit, 'build', side_effect=SystemExit('one cannot be built')), self.assertRaises(SystemExit):
            make_modkit.own_mods(kit, mods)
        self.assertEqual((self.names(mods), sorted(path.name for path in mods.parent.iterdir())), (before, ['decomp', 'images', 'kit', 'mods', 'repository']))
        make_modkit.own_mods(kit, mods)
        self.assertEqual(self.names(mods), {'mine/mod.json', 'list.json', 'one/mod.json', 'one/source/a.c', 'one/code/a.o', 'two/mod.json', 'two/README.md', 'two/data/code/x.txt'})
        self.assertEqual((mods / 'list.json').read_text(), 'what the player has switched on')

    def test_building_with_the_kit(self):
        """It leaves nothing in the kit, and hands on what the kit has to say."""
        kit = self.root.parent / 'kit'
        write(kit, {'modkit/__main__.py': 'import sys\nsys.exit("line 3 is wrong" if sys.argv[2].endswith("wrong") else 0)\n'})
        with mock.patch.dict(os.environ):
            os.environ.pop('PYTHONDONTWRITEBYTECODE', None)
            BUILD(kit, kit / 'mods/right')
            with self.assertRaisesRegex(SystemExit, r'^wrong cannot be built:\s+line 3 is wrong'):
                BUILD(kit, kit / 'mods/wrong')
        self.assertEqual([path.name for path in sorted(kit.rglob('*'))], ['modkit', '__main__.py'])


if __name__ == '__main__':
    unittest.main()
