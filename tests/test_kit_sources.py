"""Compares the sources with a built kit: set IVALICE_LEGACY_KIT to its zip."""
import json
import os
from pathlib import Path
import re
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
KIT = os.environ.get('IVALICE_LEGACY_KIT')
SCRIPTS = 'x64/scripts/'
FORGE = SCRIPTS + 'config/TheInsurgentsForgeConfig/functions/'
INVENTORY = SCRIPTS + 'config/TheInsurgentsDescriptiveInventoryConfig/'
BINARY = 'mods/deploy/ff12data/ps2data/image/ff12/test_battle/'
TOKEN = re.compile(r'''--\[(=*)\[.*?\]\1\]|--[^\n]*|\[(=*)\[.*?\]\2\]|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\s+|[\w.]+|.''', re.S)


def code(raw):
    """Lua source as tokens, without comments and spacing."""
    return [t for t in (m.group(0) for m in TOKEN.finditer(raw.decode('utf-8'))) if not t.startswith('--') and not t.isspace()]


@unittest.skipUnless(KIT, 'set IVALICE_LEGACY_KIT to a kit zip')
class KitSourcesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.kit = zipfile.ZipFile(KIT)
        cls.addClassCleanup(cls.kit.close)

    def test_forge_adapters(self):
        shipped = {int(n[len(FORGE):-4]) for n in self.kit.namelist() if n.startswith(FORGE)}
        sources = {int(p.stem): p for p in (ROOT/'package'/FORGE).glob('*.lua')}
        for path in (ROOT/'prototypes').glob('forge_*_*.lua'):
            sources.setdefault(int(path.stem.rsplit('_', 1)[1]), path)
        self.assertLessEqual(shipped, set(sources))
        for n in sorted(shipped):
            with self.subTest(function=n):
                self.assertEqual(code(sources[n].read_bytes()), code(self.kit.read(f'{FORGE}{n}.lua')))

    def test_inventory_placeholders(self):
        files = sorted((ROOT/'package'/INVENTORY).glob('*.lua'))
        self.assertEqual([p.stem for p in files], ['ch', 'cn', 'de', 'es', 'fr', 'in', 'it', 'kr'])
        for path in files:
            self.assertEqual(code(path.read_bytes()), code(self.kit.read(INVENTORY + path.name)), path.name)


if __name__ == '__main__':
    unittest.main()
