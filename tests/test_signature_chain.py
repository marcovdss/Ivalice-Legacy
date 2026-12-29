from itertools import permutations, product
from pathlib import Path
import unittest

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / 'prototypes' / 'signature_chain.lua'
FIRE, LIGHTNING, ICE, EARTH, WATER, WIND, HOLY, DARK = (1 << i for i in range(8))
ELEMENTS = (FIRE, LIGHTNING, ICE, EARTH, WATER, WIND, HOLY, DARK)
FOE = 0x500000
SECOND = 1000000

PAIRS = {frozenset((FIRE, HOLY)): 'inferno', frozenset((WIND, LIGHTNING)): 'windburst',
         frozenset((EARTH, DARK)): 'cataclysm', frozenset((ICE, WATER)): 'torrent'}
RAISED = {('inferno', WIND): 'luminescence', ('inferno', LIGHTNING): 'luminescence',
          ('windburst', FIRE): 'luminescence', ('windburst', HOLY): 'luminescence',
          ('cataclysm', ICE): 'blackHole', ('cataclysm', WATER): 'blackHole',
          ('torrent', EARTH): 'blackHole', ('torrent', DARK): 'blackHole'}


@unittest.skipIf(LuaRuntime is None, 'Lupa is not installed')
class SignatureChainTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.m = self.lua.execute(MODULE.read_text(encoding='utf-8'))
        self.window = self.m.WINDOW

    def land(self, member, element, at, foe=FOE, hp=9000, level=20, human=True, strike=0, tough=False):
        return self.m.land(self.lua.table_from(
            {'foe': foe, 'hp': hp, 'level': level, 'member': member, 'element': element, 'now': at, 'human': human,
             'strike': strike, 'tough': tough}))

    def run_chain(self, *elements, start=SECOND, step=SECOND):
        out = [self.land(i, e, start + i * step) for i, e in enumerate(elements)]
        return [(r.kind, r.finisher, r.step) for r in out]

    def test_first_skill_opens(self):
        self.assertEqual(self.run_chain(HOLY), [('open', None, 1)])

    def test_every_pair_of_elements(self):
        for a, b in product(ELEMENTS, repeat=2):
            self.m.reset()
            want = PAIRS.get(frozenset((a, b))) if a != b else None
            got = self.run_chain(a, b)[1]
            self.assertEqual(got, ('finisher', want, 2) if want else ('combo', None, 2), (a, b))

    def test_every_raise(self):
        for pair, name in PAIRS.items():
            for a, b in permutations(pair):
                for c in ELEMENTS:
                    self.m.reset()
                    want = RAISED.get((name, c))
                    got = self.run_chain(a, b, c)[2]
                    self.assertEqual(got, ('finisher', want, 3) if want else ('combo', None, 3), (name, c))

    def test_fourth_member_closes_with_any_element(self):
        for last in ELEMENTS:
            self.m.reset()
            self.assertEqual(self.run_chain(HOLY, FIRE, LIGHTNING, last)[3], ('finisher', 'arkBlast', 4))

    def test_ark_blast_needs_a_great_finisher(self):
        for run in product(ELEMENTS, repeat=4):
            self.m.reset()
            kinds = self.run_chain(*run)
            if kinds[3][1] == 'arkBlast':
                self.assertIn(kinds[2][1], ('luminescence', 'blackHole'))

    def test_a_miss_match_leaves_its_own_element(self):
        self.assertEqual(self.run_chain(HOLY, ICE, WATER)[1:], [('combo', None, 2), ('finisher', 'torrent', 3)])
        self.m.reset()
        self.assertEqual(self.run_chain(HOLY, FIRE, ICE, WATER)[2:], [('combo', None, 3), ('finisher', 'torrent', 4)])

    def test_same_member_never_chains_alone(self):
        self.land(0, HOLY, SECOND)
        again = self.land(0, FIRE, 2 * SECOND)
        self.assertEqual((again.kind, again.step), ('open', 1))

    def test_two_members_cannot_alternate_forever(self):
        self.assertEqual(self.land(0, HOLY, SECOND).step, 1)
        self.assertEqual(self.land(1, FIRE, 2 * SECOND).finisher, 'inferno')
        self.assertEqual(self.land(0, LIGHTNING, 3 * SECOND).kind, 'hit')
        self.assertEqual(self.land(2, LIGHTNING, 4 * SECOND).finisher, 'luminescence', 'the chain goes on for others')

    def test_nothing_follows_ark_blast(self):
        self.run_chain(HOLY, FIRE, LIGHTNING, HOLY)
        self.assertEqual(self.land(4, FIRE, 5 * SECOND).kind, 'hit')

    def test_a_foe_rests_after_a_finished_chain(self):
        rest = self.m.REST
        self.run_chain(HOLY, FIRE)   # ends when the window of the second link runs out
        ended = 2 * SECOND + self.window
        for at, kind in ((ended + 1, 'hit'), (ended + rest, 'hit'), (ended + rest + 1, 'open')):
            self.assertEqual(self.m.preview(FOE, 9000, 20, 2, WIND, at).kind, kind, at)
        self.assertEqual(self.m.preview(FOE, 9001, 20, 2, WIND, ended + 1).kind, 'open', 'another foe')
        self.m.reset()
        self.run_chain(HOLY, FIRE, LIGHTNING, HOLY)   # Ark Blast ends it at once
        self.assertEqual(self.m.preview(FOE, 9000, 20, 0, WIND, 4 * SECOND + rest).kind, 'hit')
        self.assertEqual(self.land(0, WIND, 4 * SECOND + rest + 1).kind, 'open')

    def test_no_rest_without_a_finisher(self):
        self.run_chain(HOLY, ICE)
        self.assertEqual(self.land(2, FIRE, 3 * SECOND + self.window).kind, 'open')

    def test_the_bonus_is_a_share_of_the_mean_strike(self):
        got = [self.land(i, e, (i + 1) * SECOND, strike=s).bonus
               for i, (e, s) in enumerate(((HOLY, 100), (FIRE, 200), (WIND, 600), (DARK, 1100)))]
        self.assertEqual(got, [0, 75, 225, 500])
        self.m.reset()
        self.assertEqual([self.land(0, HOLY, SECOND, strike=100).bonus, self.land(1, ICE, 2 * SECOND, strike=300).bonus],
                         [0, 30], 'no partner element: 15%')

    def test_the_order_of_strong_and_weak_strikes_does_not_matter(self):
        self.land(0, HOLY, SECOND, strike=3000)
        first = self.land(1, FIRE, 2 * SECOND, strike=500).bonus
        self.m.reset()
        self.land(1, FIRE, SECOND, strike=500)
        self.assertEqual(self.land(0, HOLY, 2 * SECOND, strike=3000).bonus, first)

    def test_a_tough_foe_caps_the_bonus(self):
        for tough, want in ((False, 1500), (True, 450)):
            self.m.reset()
            self.land(0, HOLY, SECOND, strike=3000, tough=tough)
            self.assertEqual(self.land(1, FIRE, 2 * SECOND, strike=3000, tough=tough).bonus, want)

    def test_window_edges(self):
        self.land(0, HOLY, SECOND)
        self.assertEqual(self.land(1, FIRE, SECOND + self.window).finisher, 'inferno')
        self.m.reset()
        self.land(0, HOLY, SECOND)
        self.assertEqual(self.land(1, FIRE, SECOND + self.window + 1).kind, 'open')

    def test_every_link_restarts_the_window(self):
        self.land(0, HOLY, SECOND)
        self.land(1, FIRE, SECOND + self.window)
        self.assertEqual(self.land(2, WIND, SECOND + 2 * self.window).finisher, 'luminescence')

    def test_a_clock_that_went_back_starts_over(self):
        self.land(0, HOLY, 10 * SECOND)
        self.assertEqual(self.land(1, FIRE, 9 * SECOND).kind, 'open')

    def test_foes_keep_their_own_chain(self):
        self.land(0, HOLY, SECOND)
        self.assertEqual(self.land(1, FIRE, 2 * SECOND, foe=FOE + 0x1C8).kind, 'open')
        self.assertEqual(self.land(1, FIRE, 2 * SECOND).finisher, 'inferno')

    def test_a_reused_address_is_a_new_foe(self):
        for change in ({'hp': 9001}, {'level': 21}):
            self.m.reset()
            self.land(0, HOLY, SECOND)
            self.assertEqual(self.land(1, FIRE, 2 * SECOND, **change).kind, 'open')

    def test_a_fallen_foe_drops_its_chain(self):
        self.land(0, HOLY, SECOND)
        self.m.drop(FOE)
        self.assertEqual(self.land(1, FIRE, 2 * SECOND).kind, 'open')

    def test_bad_input_is_ignored(self):
        self.land(0, HOLY, SECOND)
        for bad in ({'element': 0}, {'element': 3}, {'element': 256}, {'at': 0}, {'foe': 0}, {'member': None}):
            args = {'member': 1, 'element': FIRE, 'at': 2 * SECOND, **bad}
            self.assertIsNone(self.land(**args), bad)
        self.assertEqual(self.land(1, FIRE, 2 * SECOND).finisher, 'inferno')

    def test_preview_agrees_with_the_hit_and_changes_nothing(self):
        for run in product(ELEMENTS, repeat=3):
            self.m.reset()
            for i, element in enumerate(run):
                now = (i + 1) * SECOND
                shown = self.m.preview(FOE, 9000, 20, i, element, now)
                again = self.m.preview(FOE, 9000, 20, i, element, now)
                got = self.land(i, element, now)
                self.assertEqual((shown.kind, shown.finisher, shown.step), (got.kind, got.finisher, got.step))
                self.assertEqual((again.kind, again.step), (shown.kind, shown.step))

    def test_state_for_the_screen(self):
        self.assertIsNone(self.m.state(FOE, 9000, 20, SECOND))
        self.land(0, HOLY, SECOND)
        s = self.m.state(FOE, 9000, 20, 2 * SECOND)
        self.assertEqual((s.element, s.finisher, s.step, s.left), (HOLY, None, 1, self.window - SECOND))
        self.land(1, FIRE, 2 * SECOND)
        s = self.m.state(FOE, 9000, 20, 2 * SECOND)
        self.assertEqual((s.element, s.finisher, s.step, s.left), (None, 'inferno', 2, self.window))

    def test_spell_bonus_reads_the_finisher(self):
        has = self.m.spellFits
        self.assertFalse(has(FOE, 9000, 20, FIRE, SECOND))
        self.land(0, HOLY, SECOND)
        self.assertFalse(has(FOE, 9000, 20, HOLY, SECOND))
        self.land(1, FIRE, 2 * SECOND)
        for element in ELEMENTS:
            self.assertEqual(has(FOE, 9000, 20, element, 3 * SECOND), element in (FIRE, HOLY))
        self.assertFalse(has(FOE, 9000, 20, FIRE, 2 * SECOND + self.window + 1))
        self.land(2, WIND, 3 * SECOND)
        for element in ELEMENTS:
            self.assertEqual(has(FOE, 9000, 20, element, 3 * SECOND), element in (FIRE, HOLY, WIND, LIGHTNING))
        self.land(3, DARK, 4 * SECOND)
        self.assertTrue(has(FOE, 9000, 20, WIND, 4 * SECOND))
        self.assertFalse(has(FOE, 9000, 20, DARK, 4 * SECOND))

    def answer(self, member, now, *skills):
        rows = self.lua.table_from([self.lua.table_from({'slot': s, 'element': e, 'ready': r}) for s, e, r in skills])
        return self.m.answer(FOE, 9000, 20, member, rows, now)

    def test_ally_answers_only_what_a_player_started(self):
        self.assertIsNone(self.answer(1, SECOND, (0, FIRE, True)))
        self.land(0, HOLY, SECOND, human=False)
        self.assertIsNone(self.answer(1, SECOND, (0, FIRE, True)))
        self.m.reset()
        self.land(0, HOLY, SECOND)
        self.assertEqual(self.answer(1, SECOND, (0, FIRE, True)), 0)

    def test_ally_holds_a_skill_that_makes_no_finisher(self):
        self.land(0, HOLY, SECOND)
        self.assertIsNone(self.answer(1, SECOND, (0, ICE, True)))
        self.assertEqual(self.answer(1, SECOND, (0, ICE, True), (1, FIRE, True)), 1)
        self.assertIsNone(self.answer(1, SECOND, (0, ICE, True), (1, FIRE, False)))

    def test_ally_in_the_chain_waits(self):
        self.land(0, HOLY, SECOND)
        self.assertIsNone(self.answer(0, SECOND, (0, FIRE, True)))

    def test_ally_never_answers_a_resting_foe(self):
        self.run_chain(HOLY, FIRE)
        self.assertIsNone(self.answer(2, 3 * SECOND + self.window, (0, WIND, True)))

    def test_ally_closes_with_ark_blast(self):
        self.run_chain(HOLY, FIRE, WIND)
        self.assertEqual(self.answer(3, 3 * SECOND, (0, ICE, True)), 0)

    def test_chain_kept_by_allies_still_counts_as_the_players(self):
        self.land(0, HOLY, SECOND)
        self.land(1, FIRE, 2 * SECOND, human=False)
        self.assertEqual(self.answer(2, 2 * SECOND, (0, WIND, True)), 0)

    def test_open_chains_for_the_screen(self):
        self.assertEqual(len(self.m.open(SECOND)), 0)
        self.land(0, WIND, SECOND)
        self.land(0, HOLY, 2 * SECOND, foe=FOE + 0x1C8)
        self.land(1, FIRE, 3 * SECOND, foe=FOE + 0x1C8)
        rows = {r.foe: (r.code, r.left) for r in self.m.open(3 * SECOND).values()}
        self.assertEqual(rows, {FOE: (6, self.window - 2 * SECOND), FOE + 0x1C8: (9, self.window)})
        self.assertEqual(len(self.m.open(SECOND + self.window + 1)), 1, 'a chain past its window is not open')

    def test_screen_codes_are_distinct(self):
        codes = [self.m.code(e) for e in ELEMENTS] + [f.code for f in self.m.FINISHERS.values()]
        self.assertEqual(sorted(codes), list(range(1, 16)))

    def test_every_finisher_has_a_name(self):
        for name in ('inferno', 'windburst', 'cataclysm', 'torrent', 'luminescence', 'blackHole', 'arkBlast'):
            entry = self.m.FINISHERS[name]
            self.assertTrue(entry.name)
            self.assertIn(entry.tier, (2, 3, 4))


if __name__ == '__main__':
    unittest.main()
