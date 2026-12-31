import copy
import os
from pathlib import Path
import re
import struct
import unittest

from ivalice_legacy import class_skill_text as T
from ivalice_legacy.vbf import VBF

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = (ROOT/'prototypes/signature_skills.lua').read_text(encoding='utf-8')
PAIRS = (ROOT/'prototypes/pair_skills.lua').read_text(encoding='utf-8')
PATCH = T.recipe()
SKILLS = PATCH['skills'] + PATCH['pairs']


def table(texts, first_id=40000):
    n = len(texts)
    strings, at = b'', []
    for t in texts:
        at.append(8 + 4 * n + len(strings))
        strings += t + b'\0'
    end = 8 + 4 * n + len(strings)
    raw = b'st2e' + struct.pack('<7I', n, 4, 32, 0, 32 + 4 * n, 0, 0) + struct.pack(f'<{n}I', *range(first_id, first_id + n))
    return raw + struct.pack('<3I', 1, 12, 12 + end) + struct.pack(f'<{n + 2}I', n, *at, end) + strings


def lookup(raw, index):
    """The game's own steps: position below the count at +4, then the offset table of the text block at +0x14."""
    if index >= struct.unpack_from('<I', raw, 4)[0]:
        return None
    sub = struct.unpack_from('<I', raw, 20)[0] + 12
    at = sub + struct.unpack_from('<I', raw, sub + 4 + 4 * index)[0]
    return raw[at:raw.index(b'\0', at)]


def records(raw):
    """{index: every byte of the record, up to where the next one starts}"""
    n, sub = struct.unpack_from('<I', raw, 4)[0], struct.unpack_from('<I', raw, 20)[0] + 12
    at = struct.unpack_from(f'<{n + 1}I', raw, sub + 4)
    bounds = sorted(set(at))
    return {i: raw[sub + a:sub + bounds[bounds.index(a) + 1]] for i, a in enumerate(at[:-1])}


class ClassSkillTextTest(unittest.TestCase):
    def test_new_lines_follow_the_old_ones(self):
        old = [T.encode(f'line {i}') for i in range(5)]
        raw = T.append(table(old), 5, [T.encode('new a'), T.encode('new b')])
        self.assertEqual([lookup(raw, i) for i in range(8)], old + [T.encode('new a'), T.encode('new b'), None])
        self.assertEqual(struct.unpack_from('<7I', raw, 32), tuple(range(40000, 40007)))

    def test_a_table_of_another_size_is_refused(self):
        with self.assertRaises(ValueError):
            T.append(table([T.encode('x')] * 4), 5, [T.encode('new')])

    def test_the_script_points_at_the_new_lines(self):
        battle, menu = re.search(r'S\.HELP_BATTLE, S\.HELP_MENU = (\d+), (\d+)', SCRIPT).groups()
        self.assertEqual((int(battle), int(menu)), (4000 + PATCH['firstBattle'], 10000 + PATCH['firstMenu']))

    def test_the_texts_are_in_job_order_and_name_the_script_s_skills(self):
        for script, skills in ((SCRIPT, PATCH['skills']), (PAIRS, PATCH['pairs'])):
            rows = re.findall(r"""\[(\d+)\] = \{title = (?:'([^']+)'|"([^"]+)"), element = (\w+)""", script)
            self.assertEqual([(int(j), a or b, e.lower()) for j, a, b, e in rows],
                             [(i, s['name'], s['element']) for i, s in enumerate(skills)])
        first = re.search(r'S\.NAME = (\d+)', SCRIPT).group(1)
        self.assertEqual(int(first), PATCH['firstName'])

    def test_every_text_says_how_hard_the_skill_hits(self):
        strikes = [float(x) for x in re.findall(r'\[\d+\] = \{title = [^\n]*?strike = ([\d.]+)', SCRIPT + PAIRS)]
        self.assertEqual(len(strikes), len(SKILLS))
        for s, strike in zip(SKILLS, strikes):
            for line in (s['battle'], s['menu']):
                said = re.search(r'worth ([\d.]*\d) (?:attacks?|casts)', line)
                self.assertIsNotNone(said, line)
                self.assertEqual(float(said.group(1)), strike, line)

    def test_new_names_follow_the_old_ones(self):
        old = [T.word(n) for n in ('Attack', 'Quickening', 'White Whorl')]
        table = T.add_names(T.reword_names(T.word_table(old), PATCH['words']), 3, ['Winter Moon'])
        self.assertEqual(T.word_entries(table), [old[0], T.word('Class Skill'), old[2], T.word('Winter Moon')])
        with self.assertRaises(ValueError):
            T.add_names(table, 3, ['Winter Moon'])

    def test_an_unused_row_gets_the_name_and_help_of_an_item(self):
        article = b'\0\0' + T.encode('Rime Fang') + b'\0\x09\x4c\0:\x04\0\0\0'
        items = [{'row': 1, 'name': 'Gaia Fang', 'copy': 0, 'like': 'Rime Fang'}]
        named = T.word_entries(T.name_items(T.word_table([article, T.word('Reserve'), T.word('Reserve')]), items))
        self.assertEqual(named, [article, article.replace(T.encode('Rime'), T.encode('Gaia')), T.word('Reserve')])
        with self.assertRaises(ValueError):
            T.name_items(T.word_table([article, T.word('Potion')]), items)
        raw = bytearray(table([b'', T.encode('old'), b'']))
        raw[68:72] = raw[60:64]
        out = T.append(bytes(raw), 3, [], {0: (40000, T.encode('new'))})
        self.assertEqual([lookup(out, i) for i in range(3)], [T.encode('new'), T.encode('old'), b''])

    def test_the_old_word_goes_from_a_text_table(self):
        lines = ['You have quickenings.', 'Other text.', 'Learn quickenings\nhere.']
        raw = T.reword_lines(table([T.encode(x) for x in lines]), PATCH['words'], 'New line.')
        self.assertEqual([lookup(raw, i) for i in range(4)],
                         [T.encode('You have class skills.'), T.encode('Other text.'), T.encode('New line.'), None])
        with self.assertRaises(ValueError):
            T.reword_lines(raw, PATCH['words'])

    def test_a_record_with_zero_bytes_inside_is_kept_whole(self):
        wide = b'ex00' + 'TARGET INFO'.encode('utf-16-le') + b'\0'
        raw = table([wide, T.encode('Quickenings'), b'ex00\0', wide])
        out = T.reword_lines(raw, PATCH['words'])
        before, after = records(raw), records(out)
        self.assertEqual(before[0], wide + b'\0')
        self.assertEqual([i for i in range(4) if before[i] != after[i]], [1])
        self.assertEqual(after[1], T.encode('Class Skills') + b'\0')

    def test_the_old_word_inside_a_wide_record_is_refused(self):
        for record in (b'ex00' + 'Quickenings'.encode('utf-16-le') + b'\0', T.encode('Quickenings') + b'\0x'):
            with self.assertRaises(ValueError):
                T.reword_lines(table([T.encode('Quickening'), record]), PATCH['words'])

    def test_lines_that_do_not_fit_are_refused(self):
        for change in ({'battle': 'Deal {holy} ' + 'x' * 90}, {'battle': 'No icon.'}, {'menu': 'one line'},
                       {'menu': 'x' * 65 + '\ny'}, {'battle': 'Deal {fire} fire damage.'}, {'name': 'x' * 21}):
            bad = copy.deepcopy(PATCH)
            bad['skills'][0].update(change)
            with self.assertRaises(ValueError):
                T.check(bad)

    @unittest.skipUnless(os.environ.get('IVALICE_LEGACY_GAME'), 'set IVALICE_LEGACY_GAME')
    def test_the_game_s_own_tables_only_gain_what_they_should(self):
        files = T.sources(VBF(Path(os.environ['IVALICE_LEGACY_GAME'])/'FFXII_TZA.vbf'))
        out = {k[len(T.DEPLOY):]: v for k, v in T.build_files(files, PATCH).items()}
        self.assertEqual(set(out), set(files))
        names = T.word_entries(out[T.ACTION_NAMES])
        before = T.word_entries(files[T.ACTION_NAMES])
        self.assertEqual([i for i, (a, b) in enumerate(zip(before, names)) if a != b], [i['row'] for i in PATCH['items']] + [543])
        self.assertEqual(names[545:], [T.word(s['name']) for s in SKILLS])
        self.assertEqual(before[209], T.word('White Whorl'))
        for path, at in ((T.LICENSE_NAMES, 361), (T.LICENSE_GROUPS, 6)):
            a, b = T.word_entries(files[path]), T.word_entries(out[path])
            self.assertEqual([(i, y) for i, (x, y) in enumerate(zip(a, b)) if x != y], [(at, T.word('Class Skill'))])
        old = T.encode('uickening')
        for path in (T.LICENSE_HELP, T.MENU_TITLES, T.MENU_MESSAGES):
            n = struct.unpack_from('<I', files[path], 4)[0]
            self.assertEqual(struct.unpack_from('<I', out[path], 4)[0], n)
            before, after = records(files[path]), records(out[path])
            changed = [i for i in range(n) if before[i] != after[i]]
            self.assertEqual(changed, [i for i in range(n) if old in before[i]], path)
            self.assertTrue(changed)
            for i in changed:
                self.assertNotIn(old, after[i])
                self.assertEqual(after[i], lookup(out[path], i) + b'\0')
        for path, first in ((T.BATTLE_HELP, 322), (T.MENU_HELP, 251)):
            before, after = records(files[path]), records(out[path])
            own = {PATCH['espers']['firstRow'] + i: x for i, x in enumerate(PATCH['espers']['lines'])} if path == T.BATTLE_HELP else {}
            items = {i['row'] if path == T.BATTLE_HELP else i['menuRow']: i['battle' if path == T.BATTLE_HELP else 'menu'] for i in PATCH['items']}
            kept = [i for i in range(first) if i not in own and i not in items]
            for i, line in items.items():
                self.assertEqual((lookup(files[path], i), lookup(out[path], i)), (b'', T.text(line)))
            self.assertEqual([lookup(out[path], i) for i in kept], [lookup(files[path], i) for i in kept])
            for i, line in own.items():
                self.assertEqual(lookup(out[path], i), T.text(line))
                self.assertTrue(line.startswith('Summon ') and lookup(files[path], i).startswith(T.encode(line.split('.')[0])))

    @unittest.skipUnless(os.environ.get('IVALICE_LEGACY_GAME'), 'set IVALICE_LEGACY_GAME')
    def test_an_installed_kit_with_the_new_names_has_every_line(self):
        root = Path(os.environ['IVALICE_LEGACY_GAME'])/T.DEPLOY
        if not (root/T.ACTION_NAMES).is_file():
            self.skipTest('the installed kit has no class skill names')
        names = T.word_entries((root/T.ACTION_NAMES).read_bytes())[545:]
        shipped = SKILLS[:len(names)]
        self.assertIn(len(names), (12, len(SKILLS)))
        self.assertEqual(names, [T.word(s['name']) for s in shipped])
        battle, menu = (root/T.BATTLE_HELP).read_bytes(), (root/T.MENU_HELP).read_bytes()
        for i, s in enumerate(shipped):
            self.assertEqual(lookup(battle, PATCH['firstBattle'] + i), T.text(s['battle']))
            self.assertEqual(lookup(menu, PATCH['firstMenu'] + i), T.encode(s['menu']))


if __name__ == '__main__':
    unittest.main()
