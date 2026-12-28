"""The list of the files on the three discs, with made-up ones."""
import json
import lzma
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import files_of_discs  # noqa: E402
from modkit.tests import made_up  # noqa: E402


class ListOfFiles(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.target = self.folder / 'files.json.xz'
        self.discs = [made_up.make_disc(self.folder, version) for version in reversed(made_up.LANGUAGES)]

    def make(self, *discs):
        with mock.patch.object(files_of_discs, 'TARGET', self.target), mock.patch.object(sys, 'argv', ['files_of_discs.py', *map(str, discs)]), \
                mock.patch('builtins.print'):
            files_of_discs.main()

    def test_three_discs(self):
        self.make(*self.discs)
        found = json.loads(lzma.decompress(self.target.read_bytes()))
        contents = {language: made_up.files_for(language) for languages in made_up.LANGUAGES.values() for language in languages}
        self.assertEqual(found, made_up.files_of_discs(contents))
        self.assertEqual(list(found), sorted(found))
        # The kit splits these keys at the blanks. The languages stand in the order of the releases, in whatever order the discs were named
        self.assertEqual(list(found['stage/seaside_a/start.luc']), ['us uk fr de es it jp'])

    def test_needs_all_three(self):
        for discs in (self.discs[:2], [self.discs[0], self.discs[0], self.discs[1]]):
            with self.assertRaises(SystemExit):
                self.make(*discs)
        self.assertFalse(self.target.exists())


if __name__ == '__main__':
    unittest.main()
