import copy
import json
import os
from pathlib import Path
import re
import struct
import unittest

from ivalice_legacy import king_spoils as K

ROOT = Path(__file__).resolve().parents[1]
PATCH = json.loads((ROOT/'patches/king_spoils.json').read_text(encoding='utf-8'))
TABLE = (ROOT/'package/x64/scripts/IvaliceLegacy/k3_table.lua').read_text(encoding='utf-8')


class KingSpoilsRecipeTest(unittest.TestCase):
    def test_spoils_and_pieces_match_the_drop_table(self):
        rows = re.findall(r'name = "([^"]+)".*?spoil = (0x\w+), piece = (0x\w+)', TABLE)
        self.assertEqual({n: int(s, 16) - K.LOOT_BASE for n, s, _ in rows}, {s['king']: s['row'] for s in PATCH['spoils']})
        dropped = {n: int(p, 16) for n, _, p in rows}
        for recipe in PATCH['recipes']:
            pieces = [p for p, _ in recipe['pieces']]
            self.assertEqual(pieces, [dropped[k] for k in recipe['kings'] if dropped[k] in pieces], recipe['name'])

    def test_bad_recipes_are_refused(self):
        for mutate in (lambda p: p['spoils'].pop(),
                       lambda p: p['spoils'][0].update(help='one line'),
                       lambda p: p['spoils'][0].update(help='x' * 85 + '\ny'),
                       lambda p: p['spoils'][1].update(name=p['spoils'][0]['name']),
                       lambda p: p['recipes'][0].update(kings=p['recipes'][1]['kings']),
                       lambda p: p['recipes'][0].update(pieces=[])):
            bad = copy.deepcopy(PATCH)
            mutate(bad)
            with self.assertRaises(ValueError):
                K.check(bad)

    def test_names_get_their_article_and_plural(self):
        self.assertEqual(K.plural('Dustia Ash'), K.encode('Dustia Ashes'))
        self.assertEqual(K.plural('Big Tooth'), K.encode('Big Teeth'))
        self.assertEqual(K.plural('Vishno Scale'), K.PLURAL_S)
        self.assertEqual(K.article('Aerieel Wing'), K.encode('an '))

    def test_help_strings_are_appended(self):
        head = b'st2e' + struct.pack('<5I', 2, 4, 32, 0, 40) + bytes(16)
        strings = b'\0' + K.encode('Old') + b'\0'
        sub = struct.pack('<4I', 2, 16, 17, 16 + len(strings)) + strings
        raw = head + struct.pack('<3I', 1, 12, 12 + len(sub)) + sub
        out = K.set_help(raw + bytes(-len(raw) % 4), {0: 'New'})
        at = struct.unpack_from('<3I', out, 56)
        self.assertEqual(out[52 + at[0]:52 + at[0] + 4], K.encode('New') + b'\0')
        self.assertEqual(out[52 + at[1]:52 + at[1] + 4], K.encode('Old') + b'\0')


@unittest.skipUnless(os.environ.get('IVALICE_LEGACY_GAME'), 'set IVALICE_LEGACY_GAME for source integration')
class KingSpoilsBuildTest(unittest.TestCase):
    def test_six_files_match_their_pins(self):
        files = K.build(os.environ['IVALICE_LEGACY_GAME'])
        self.assertEqual(sorted(K.sha(raw) for raw in files.values()), sorted(PATCH['resultSha256'].values()))


if __name__ == '__main__':
    unittest.main()
