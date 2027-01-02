"""The mods of two games that meet: what counts, how each is named, and what the players read when they do not match."""
from __future__ import annotations

import ctypes
import json
import shutil
import struct
import tempfile
import time
import unittest
from pathlib import Path

from coop_native_support import native_test
from coop_online_support import Game, coop_dll
from test_coop_online import OnlineCase

LUA = 'x64/scripts/'
DATA = 'mods/deploy/ff12data/ps2data/'
QUICK = 'Quick Casting-366-1-1-0-1738516666'
FOES = 'Instanced Foes 528 1.0.1 2026-11-03T03-28Z ZW40oLTbX'
FORGE = "The Insurgent's Forge-386-1-0-3-1745770544"
LEGACY = 'IvaliceLegacy-0.1.112'
MODS = {QUICK: [LUA + 'QuickCasting.lua'], FOES: [LUA + 'InstancedFoes.lua', LUA + 'InstancedFoes/a.lua'], FORGE: [LUA + 'TheInsurgentsForge/x.lua'],
        LEGACY: [DATA + 'image/ff12/battle.bin', LUA + 'IvaliceLegacyCoop.lua']}
PAGE = 'https://www.nexusmods.com/finalfantasy12/mods/'
LOOKS = [LUA + 'DynamicDescription/a.lua', LUA + 'config/HuntersInsightConfig.lua', DATA + 'obj_finish/in/a.ca', DATA + 'plan_master/de/a.bin',
         LUA + 'config/IvaliceLegacy/coop.json', LUA + 'notes.txt', LUA + '__folder_managed_by_vortex']


class ModFolders(OnlineCase):
    def setUp(self):
        super().setUp()
        self.root = Path(tempfile.mkdtemp(prefix='ilc-mods-'))
        self.addCleanup(shutil.rmtree, self.root, True)

    def folder(self, name: str, mods: dict, extra: dict | None = None, listed: bool = True) -> Path:
        """A game folder. `listed`: the mod manager's file is there."""
        root, files = self.root / name, []
        for mod, paths in mods.items():
            for path in paths:
                files.append({'relPath': path.replace('/', '\\'), 'source': mod, 'target': '', 'time': 1})
        for path, text in {**{f['relPath'].replace('\\', '/'): f['relPath'] for f in files}, **(extra or {})}.items():
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_text(text, encoding='utf-8')
        (root / 'x64').mkdir(parents=True, exist_ok=True)
        if listed:
            (root / 'vortex.deployment.json').write_text(json.dumps({'stagingPath': 'C:\\Users\\Nobody', 'files': files}, indent=2), encoding='utf-8')
        return root


@native_test
class ModListTest(ModFolders):
    @classmethod
    def setUpClass(cls):
        cls.dll = ctypes.WinDLL(str(coop_dll()))

    def read(self, root: Path) -> bytes:
        out = ctypes.create_string_buffer(1 << 20)
        self.dll.ILCT_OnlineModFolder(str(root / 'x64'))
        self.dll.ILCT_OnlineReadMods()
        for _ in range(500):
            n = self.dll.ILCT_OnlinePackMods(out)
            if n:
                return out.raw[:n]
            time.sleep(0.01)
        self.fail('not read')

    def compare(self, mine: bytes, theirs: bytes) -> tuple[int, str]:
        out = ctypes.create_string_buffer(1 << 16)
        return self.dll.ILCT_OnlineDescribeMods(mine, len(mine), theirs, len(theirs), b'Party One', out, len(out)), out.value.decode('ascii')

    def test_names_of_the_mod_manager(self):
        out = ctypes.create_string_buffer(64)
        for folder, want in {QUICK: (366, 'Quick Casting', '1.1.0'), FOES: (528, 'Instanced Foes', '1.0.1'), FORGE: (386, "The Insurgent's Forge", '1.0.3'),
                             LEGACY: (0, 'Ivalice Legacy', ''), 'My {own} mod': (0, 'My ?own? mod', ''), '': (0, 'Unnamed mod', ''),
                             'x' * 90: (0, 'x' * 43, '')}.items():
            self.dll.ILCT_OnlineNameMod(folder.encode(), out)
            nexus, name, version = struct.unpack('<I44s16s', out.raw)
            self.assertEqual((nexus, name.rstrip(b'\0').decode(), version.rstrip(b'\0').decode()), want)

    def test_what_does_not_match(self):
        host = self.read(self.folder('host', MODS, {LUA + 'config/QuickCastingConfig.lua': 'fast', **{p: 'host' for p in LOOKS}}))
        self.assertNotIn(b'Nobody', host)
        same = self.read(self.folder('same', MODS, {LUA + 'config/QuickCastingConfig.lua': 'fast', **{p: 'friend' for p in LOOKS}}, listed=False))
        self.assertEqual(self.compare(same, host), (0, "Your mods and Party One's are the same.\r\n"), 'looks differ, and one has no mod manager')
        newer = FOES.replace('1.0.1', '1.0.2')
        other = self.read(self.folder('other', {newer: MODS[FOES], FORGE: MODS[FORGE], LEGACY: MODS[LEGACY], 'Summons For All-381-1-0-0-1733737207':
                                                [LUA + 'SummonsForAll.lua']},
                                      {LUA + 'InstancedFoes.lua': 'new', DATA + 'image/ff12/battle.bin': 'new', LUA + 'config/TheInsurgentsForgeConfig.lua': 'b'}))
        host = self.read(self.folder('host', MODS, {LUA + 'config/TheInsurgentsForgeConfig.lua': 'a'}))
        count, text = self.compare(other, host)
        blocks = [b.split('\r\n') for b in text.strip().split('\r\n\r\n')]
        self.assertEqual(count, 5)
        self.assertEqual(blocks[1:], [
            ['You do not have:', f'  Quick Casting 1.1.0   {PAGE}366'],
            ['Party One does not have:', f'  Summons For All 1.0.0   {PAGE}381'],
            ['Another version:', f'  Instanced Foes: you have 1.0.2, Party One has 1.0.1   {PAGE}528'],
            ['Some files are not the same:', '  Ivalice Legacy'],
            ['Other settings:', f"  The Insurgent's Forge   {PAGE}386"]])

    def test_mods_that_differ_by_their_settings_only_are_named(self):
        self.dll.ILCT_OnlineModSettings.restype = ctypes.c_char_p
        names = ['ForgeConfig.lua', 'QuickCastingConfig.lua', *[f'SettingsOfMod{k}.lua' for k in range(6)]]

        def told(count: int) -> bytes:
            mine, theirs = (self.read(self.folder(who, MODS, {f'{LUA}config/{n}': who for n in names[:count]})) for who in ('host', 'friend'))
            self.assertEqual(self.compare(mine, theirs)[0], count)
            return self.dll.ILCT_OnlineModSettings()
        self.assertEqual(told(0), b'')
        self.assertRegex(told(1), rb'^[A-Z][A-Za-z ]+\.$')
        many = told(8)
        self.assertRegex(many, rb'^[^,]+(, [^,]+)+ and \d more\.$')
        self.assertLess(len(many), 72)
        host = self.read(self.folder('host', MODS, {f'{LUA}config/{names[0]}': 'a'}))
        self.compare(self.read(self.folder('other', {FORGE: MODS[FORGE]}, {f'{LUA}config/{names[0]}': 'b'})), host)
        self.assertEqual(self.dll.ILCT_OnlineModSettings(), b'', 'a missing mod comes first')

    def test_damaged_lists(self):
        good = self.read(self.folder('host', MODS))
        self.assertEqual(self.compare(good, good)[0], 0)
        labels, files = struct.unpack_from('<II', good)
        last = 8 + 64 * labels + 24 * (files - 1)
        twice = good[:last] + good[last - 24:last]
        for bad in (b'', good[:7], good[:-1], good + b'\0', struct.pack('<II', 97, files) + good[8:], struct.pack('<II', labels, 5000) + good[8:],
                    struct.pack('<II', 0, 0), good[:last + 16] + bytes([labels]) + good[last + 17:], good[:last + 17] + b'\2' + good[last + 18:], twice):
            self.assertEqual(self.compare(good, bad)[0], -1)


@native_test
class ModSessionTest(ModFolders):
    def at(self, game: Game, root: Path) -> Game:
        game.do('call', 'ILCT_OnlineModFolder', str(root / 'x64'))
        return game

    def test_both_read_about_it_and_the_host_about_everybody(self):
        host_at, other_at = self.folder('host', MODS), self.folder('friend', {FORGE: MODS[FORGE], LEGACY: MODS[LEGACY]})
        host = self.at(self.game(), host_at)
        host.host()
        host.wait(lambda s: s['state'] == 'HOSTING')
        for name, root in (('Party One', other_at), ('Party Two', self.folder('same', MODS))):
            friend = self.at(self.game(), root)
            friend.connect(self.port, name=name)
            host.do('command', 'ANSWER', peer=host.wait(lambda s: s['asks_name'] == name)['asks'], accept=1)
            if name == 'Party One':
                s = host.wait(lambda s: 'other mods' in s['text'])
                self.assertEqual(s['text'], 'Party One has other mods: read IvaliceLegacy-Mods.txt in the game folder.')
        report = host_at / 'IvaliceLegacy-Mods.txt'
        end = time.time() + 10
        while 'Party Two' not in report.read_text() and time.time() < end:
            host.status()
        text = report.read_text()
        self.assertIn(f'Party One does not have:\n  Quick Casting 1.1.0   {PAGE}366\n  Instanced Foes 1.0.1   {PAGE}528\n', text)
        self.assertTrue(text.endswith("Your mods and Party Two's are the same.\n"), text)
        self.assertIn('mods compared, 0 do not match', host.do('log'))


if __name__ == '__main__':
    unittest.main()
