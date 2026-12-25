"""Offline replay of k3_spoils.lua (through foe_layer.lua) against Instanced Foes stand-ins."""
import unittest

import king_spoils_support as T

E = 0xFFFF
NEKHBET = 331                     # Bestiary entry; class +0x52 = 330
ETHERIAN = 302
LARVA_EATER = None                # looked up from the table
FIREMANE = 16876
GABRANTH = 16882


def king(rt, entry):
    k = rt.eval(f'L.spoils.table.kings[{entry}]')
    ids = [int(x) for x in k.ids.keys()]
    return {'name': k.name, 'spoil': k.spoil, 'piece': k.piece, 'spoilSlot': k.spoilSlot, 'pieceSlot': k.pieceSlot,
            'nameId': ids[0], 'native': {int(a): int(b) for a, b in k.native.items()}}


def entry_of(rt, name):
    for e, k in rt.eval('L.spoils.table.kings').items():
        if k.name == name:
            return int(e)
    raise KeyError(name)


def king_foe(rt, entry, life=1, drops=None, **kw):
    k = king(rt, entry)
    d = [E] * 5
    for s, v in k['native'].items():
        d[s - 1] = v
    d[4] = kw.pop('d5', 0x10F1)              # a guaranteed best drop in D5
    return T.new_foe(rt, entry=entry, name=k['nameId'], drops=drops or d, life=life, **kw), k


class Boot(unittest.TestCase):
    def test_hook_starts_module(self):
        rt = T.runtime()
        self.assertTrue(rt.eval('L.spoils ~= nil'))
        self.assertTrue(any('ready: 80 Kings, 19 boss rows' in p for p in T.printed(rt)), T.printed(rt))
        self.assertEqual(rt.eval('#listeners'), 2)

    def test_missing_module_leaves_layer_running(self):
        rt = T.S.lua({'crown_table': T.FIXED_CROWN_TABLE, 'k3_spoils': "error('no such file')",
                      'foe_layer': (T.LUA / 'foe_layer.lua').read_text(encoding='utf-8')})
        rt.execute(T.EXTRA)
        T.S.set_world(rt, 229)
        rt.execute("L = loadfile('scripts/IvaliceLegacy/foe_layer.lua', 't', _ENV)() L.register()")
        self.assertTrue(rt.eval('L.spoils == nil'))
        self.assertTrue(any('King spoils unavailable' in p for p in T.printed(rt)))
        self.assertTrue(any('ready (location' in p for p in T.printed(rt)))
        self.assertEqual(rt.eval('#listeners'), 1)


class FirstKill(unittest.TestCase):
    def test_first_kill_spoil_and_piece_forced_d5_kept(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET)
        T.spawn(rt, foe)
        d = T.drops(foe)
        self.assertEqual(d[k['pieceSlot'] - 1], k['piece'])
        self.assertEqual(d[k['spoilSlot'] - 1], k['spoil'])
        self.assertEqual(d[4], 0x10F1)
        self.assertEqual(T.forced(foe), sorted([k['pieceSlot'], k['spoilSlot']]))
        self.assertEqual((k['spoil'], k['piece'], k['pieceSlot'], k['spoilSlot']), (0x2118, 0x116A, 2, 4))

    def test_second_spawn_after_owning_spoil_is_rare_only(self):
        rt = T.runtime()
        first, k = king_foe(rt, NEKHBET, life=1)
        T.spawn(rt, first)
        rt.globals().lifeStates[1] = 0
        T.set_loot(rt, k['spoil'], owned=1)
        second, _ = king_foe(rt, NEKHBET, life=2)
        T.spawn(rt, second)
        d = T.drops(second)
        self.assertEqual(d[k['pieceSlot'] - 1], E)
        self.assertEqual(d[k['spoilSlot'] - 1], k['spoil'])
        self.assertEqual(T.forced(second), [])

    def test_respawn_reuse_clears_force_and_piece(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET, life=1)
        T.spawn(rt, foe, 1)
        self.assertEqual(T.forced(foe), [2, 4])
        T.set_loot(rt, k['spoil'], owned=1)
        foe.lifeId = 5                         # the reused block: same unit copy and abilities, new life
        T.spawn(rt, foe, 2)
        self.assertEqual(T.drops(foe)[1], E)
        self.assertEqual(T.drops(foe)[3], k['spoil'])
        self.assertEqual(T.forced(foe), [])

    def test_respawn_reuse_while_open_stays_forced(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET, life=1)
        T.spawn(rt, foe, 1)
        T.spawn(rt, foe, 2)
        self.assertEqual(T.forced(foe), [2, 4])
        self.assertEqual(T.drops(foe)[1:4:2], [k['piece'], k['spoil']])

    def test_respawn_new_unit_handled(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET, life=1)
        T.spawn(rt, foe, 3)
        self.assertEqual(T.forced(foe), [2, 4])


class Gate(unittest.TestCase):
    def test_sold_only_closes(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET)
        T.set_loot(rt, k['spoil'], owned=0, sold=1)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])
        self.assertEqual(T.drops(foe)[1], E)
        self.assertEqual(T.drops(foe)[3], k['spoil'])

    def test_owned_only_closes(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET)
        T.set_loot(rt, k['spoil'], owned=2, sold=0)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])

    def test_owned_word_held_bits_ignored(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET)
        T.set_loot(rt, k['spoil'], owned=0x0400)    # held count bits only, owned 0
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [2, 4])

    def test_recipe_purchase_reset_does_not_reopen(self):
        rt = T.runtime()
        T.set_loot(rt, 0x2118, owned=0, sold=1)
        rt.execute('L.spoils.observe(229)')
        T.set_loot(rt, 0x2118, owned=0, sold=0)     # a Bazaar purchase resets the sold counter
        foe, k = king_foe(rt, NEKHBET)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])

    def test_received_kept_with_the_save(self):
        rt = T.runtime()
        T.set_loot(rt, 0x2118, owned=1)
        data = rt.eval("saveHandlers['IvaliceLegacySpoils']()")
        listed = list(data.received.values())
        self.assertIn('s%d' % 0x2118, listed)
        rt2 = T.runtime()
        rt2.globals().loadHandlers['IvaliceLegacySpoils']('x', rt2.table_from({'schema': 1,
                                                                               'received': rt2.table_from(listed)}))
        foe, k = king_foe(rt2, NEKHBET)
        T.spawn(rt2, foe)
        self.assertEqual(T.forced(foe), [])

    def test_save_without_sidecar_starts_open(self):
        rt = T.runtime()
        T.set_loot(rt, 0x2118, owned=1)
        rt.execute('L.spoils.observe(229)')
        rt.globals().loadHandlers['IvaliceLegacySpoils']('x', None)
        T.set_loot(rt, 0x2118, owned=0)
        foe, _ = king_foe(rt, NEKHBET)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [2, 4])

    def test_title_screen_resets_and_skips_observe(self):
        rt = T.runtime()
        T.set_loot(rt, 0x2118, owned=1)
        self.assertFalse(rt.eval('L.spoils.observe(12)'))
        self.assertTrue(rt.eval('L.spoils.received["s8472"] == nil'))

    def test_unreadable_counters_force_nothing(self):
        rt = T.runtime(base=False)
        foe, k = king_foe(rt, NEKHBET)
        foe.unit.drops[4] = k['spoil']
        foe.abilities.alwaysDrops.add('drop4')
        T.spawn(rt, foe, 2)
        self.assertEqual(T.forced(foe), [])
        self.assertEqual(T.drops(foe)[3], E)

    def test_no_save_handlers_still_works(self):
        rt = T.runtime(save_handlers=False)
        self.assertTrue(any('no save handlers' in p for p in T.printed(rt)))
        foe, _ = king_foe(rt, NEKHBET)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [2, 4])


class Copies(unittest.TestCase):
    def test_two_copies_one_carrier(self):
        rt = T.runtime(location=900)
        e = entry_of(rt, 'Larva Eater')
        a, k = king_foe(rt, e, life=11)
        b, _ = king_foe(rt, e, life=12)
        T.spawn(rt, a)
        T.spawn(rt, b)
        self.assertEqual(T.forced(a), sorted([k['spoilSlot']] + ([k['pieceSlot']] if k['piece'] else [])))
        self.assertEqual(T.drops(a)[k['spoilSlot'] - 1], k['spoil'])
        self.assertEqual(T.forced(b), [])
        self.assertEqual([T.drops(b)[k['pieceSlot'] - 1], T.drops(b)[k['spoilSlot'] - 1]], [E, E])

    def test_claim_released_when_carrier_gone(self):
        rt = T.runtime(location=900)
        e = entry_of(rt, 'Evil Spirit')
        a, k = king_foe(rt, e, life=21)
        T.spawn(rt, a)
        rt.globals().lifeStates[21] = 0
        c, _ = king_foe(rt, e, life=23)
        T.spawn(rt, c)
        self.assertEqual(T.forced(c), sorted([k['spoilSlot']] + ([k['pieceSlot']] if k['piece'] else [])))

    def test_carrier_away_keeps_claim(self):
        rt = T.runtime(location=900)
        e = entry_of(rt, 'Rain Dancer')
        a, _ = king_foe(rt, e, life=31)
        T.spawn(rt, a)
        rt.globals().lifeStates[31] = 1
        b, _ = king_foe(rt, e, life=32)
        T.spawn(rt, b)
        self.assertEqual(T.forced(b), [])

    def test_map_jump_drops_claims(self):
        rt = T.runtime(location=900)
        e = entry_of(rt, 'Helvinek')
        a, _ = king_foe(rt, e, life=41)
        T.spawn(rt, a)
        rt.globals().events['onMapJump'](901)
        b, k = king_foe(rt, e, life=41)       # a life id number reused on the new map
        T.spawn(rt, b)
        self.assertEqual(T.forced(b), sorted([k['pieceSlot'], k['spoilSlot']]))

    def test_a_late_async_map_jump_keeps_the_new_maps_claim(self):
        rt = T.runtime(location=900)
        e = entry_of(rt, 'Helvinek')
        a, _ = king_foe(rt, e, life=41)
        T.spawn(rt, a)
        rt.globals().syncEvents['onMapJump'](901)
        b, k = king_foe(rt, e, life=41)
        T.spawn(rt, b)
        self.assertEqual(T.forced(b), sorted([k['pieceSlot'], k['spoilSlot']]))
        rt.globals().events['onMapJump'](901)              # the async callback arrives after the first spawn
        c, _ = king_foe(rt, e, life=42)
        T.spawn(rt, c)
        self.assertEqual(T.forced(c), [], 'one carrier: the second copy on the new map is plain')


class Refused(unittest.TestCase):
    def test_town_refused(self):
        rt = T.runtime(location=229, towns=(229,))
        foe, k = king_foe(rt, NEKHBET)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])
        self.assertEqual(T.drops(foe)[:4], [E] * 4)

    def test_trial_refused(self):
        rt = T.runtime(location=1200)
        foe, _ = king_foe(rt, NEKHBET)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])

    def test_trial_unknown_refused(self):
        rt = T.runtime()
        rt.execute('L.trialPredicate = function() error("unreadable") end')
        foe, _ = king_foe(rt, NEKHBET)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])

    def test_refusal_clears_reused_spoil(self):
        rt = T.runtime(location=1200)
        foe, k = king_foe(rt, NEKHBET)
        foe.unit.drops[4] = k['spoil']
        foe.abilities.alwaysDrops.add('drop4')
        T.spawn(rt, foe, 2)
        self.assertEqual(T.drops(foe)[3], E)
        self.assertEqual(T.forced(foe), [])

    def test_ally_refused(self):
        rt = T.runtime()
        foe, _ = king_foe(rt, NEKHBET, is_foe=0)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])

    def test_wrong_name_refused(self):
        rt = T.runtime()
        foe = T.new_foe(rt, entry=NEKHBET, name=16447)
        T.spawn(rt, foe)
        self.assertEqual(T.forced(foe), [])

    def test_filled_slot_left_alone(self):
        rt = T.runtime()
        foe, k = king_foe(rt, NEKHBET)
        foe.unit.drops[2] = 0x2069
        T.spawn(rt, foe)
        self.assertEqual(T.drops(foe)[1], 0x2069)
        self.assertEqual(T.forced(foe), [4])
        self.assertTrue(any('left alone' in p for p in T.printed(rt)))

    def test_d5_never_touched(self):
        rt = T.runtime()
        for e, kk in rt.eval('L.spoils.table.kings').items():
            self.assertNotIn(5, (kk.spoilSlot, kk.pieceSlot))
            self.assertNotEqual(kk.pieceSlot, kk.spoilSlot)


class Etherian(unittest.TestCase):
    def test_etherian_uses_d3_then_restores_pole(self):
        rt = T.runtime(location=506)
        foe, k = king_foe(rt, ETHERIAN, d5=0x1040)
        self.assertEqual((k['pieceSlot'], k['spoilSlot'], k['native'][3]), (3, 4, 0x1040))
        rt.execute(f'L.spoils.table.kings[{ETHERIAN}].piece = 0x1111')     # stand-in until P6-P9 lands
        T.spawn(rt, foe)
        self.assertEqual(T.drops(foe)[2:4], [0x1111, k['spoil']])
        self.assertEqual(T.forced(foe), [3, 4])
        T.set_loot(rt, k['spoil'], owned=1)
        T.spawn(rt, foe, 2)
        self.assertEqual(T.drops(foe)[2:5], [0x1040, k['spoil'], 0x1040])
        self.assertEqual(T.forced(foe), [])

    def test_etherian_piece_d3_spoil_d4(self):
        rt = T.runtime(location=506)
        foe, k = king_foe(rt, ETHERIAN, d5=0x1040)
        self.assertIsNotNone(k['piece'])
        T.spawn(rt, foe)
        self.assertEqual(T.drops(foe)[2:4], [k['piece'], k['spoil']])
        self.assertEqual(T.forced(foe), [3, 4])


def own(foe):
    return [s for s in T.forced(foe) if s != 5]          # D5 is the story crown's rarest-steal slot


class Bosses(unittest.TestCase):
    def boss(self, rt, name, life=1, boss=1, hunt=1, is_foe=1):
        return T.new_foe(rt, entry=None, name=name, life=life, boss=boss, hunt=hunt, is_foe=is_foe)

    def test_reward_once(self):
        rt = T.runtime(location=329)
        f = self.boss(rt, FIREMANE, boss=0)
        T.spawn(rt, f)
        self.assertEqual(T.drops(f)[0], 0x10A8)
        self.assertEqual(own(f), [1])
        T.set_equip(rt, 0x10A8, 1)
        g = self.boss(rt, FIREMANE, life=2, boss=0)
        T.spawn(rt, g)
        self.assertEqual(T.drops(g)[0], E)
        self.assertEqual(own(g), [])

    def test_a_copy_owned_before_the_fight_does_not_cancel_the_reward(self):
        rt = T.runtime(location=329)
        T.set_equip(rt, 0x10A8, 1)                            # bought in a shop first
        rt.execute('L.spoils.observe(329)')
        f = self.boss(rt, FIREMANE, boss=0)
        T.spawn(rt, f)
        self.assertEqual(T.drops(f)[0], 0x10A8)
        self.assertEqual(own(f), [1])
        rt.execute('L.spoils.observe(329)')
        rt.globals().lifeStates[1] = 0
        g = self.boss(rt, FIREMANE, life=2, boss=0)
        T.spawn(rt, g)
        self.assertEqual(own(g), [1], 'not picked up yet: a later spawn still carries it')
        T.set_equip(rt, 0x10A8, 2)                            # picked up
        rt.globals().lifeStates[2] = 0
        h = self.boss(rt, FIREMANE, life=3, boss=0)
        T.spawn(rt, h)
        self.assertEqual(own(h), [])

    def test_reward_sticky_after_selling(self):
        rt = T.runtime(location=329)
        f = self.boss(rt, FIREMANE, boss=0)
        T.spawn(rt, f)
        T.set_equip(rt, 0x10A8, 1)                            # picked up
        rt.execute('L.spoils.observe(329)')
        T.set_equip(rt, 0x10A8, 0)                            # sold
        g = self.boss(rt, FIREMANE, life=2, boss=0)
        T.spawn(rt, g)
        self.assertEqual(own(g), [])

    def test_a_picked_up_reward_is_kept_with_the_save(self):
        rt = T.runtime(location=329)
        f = self.boss(rt, FIREMANE, boss=0)
        T.spawn(rt, f)
        T.set_equip(rt, 0x10A8, 1)
        saved = rt.eval('saveHandlers.IvaliceLegacySpoils()')
        T.set_equip(rt, 0x10A8, 0)
        rt.globals().loadHandlers['IvaliceLegacySpoils']('x', saved)
        g = self.boss(rt, FIREMANE, life=2, boss=0)
        T.spawn(rt, g)
        self.assertEqual(own(g), [])

    def test_shared_name_told_apart_by_location(self):
        rt = T.runtime(location=779)                          # bhm_b01: final Gabranth, kept empty
        f = self.boss(rt, GABRANTH)
        T.spawn(rt, f)
        self.assertEqual(T.drops(f)[0], E)
        T.set_location(rt, 668)                               # dgl_g01
        g = self.boss(rt, GABRANTH, life=2)
        T.spawn(rt, g)
        self.assertEqual(T.drops(g)[0], 0x10F0)

    def test_one_carrier_per_boss_row(self):
        rt = T.runtime(location=406)
        a = self.boss(rt, 16875, life=1)
        b = self.boss(rt, 16875, life=2)
        T.spawn(rt, a)
        T.spawn(rt, b)
        self.assertEqual(own(a), [1])
        self.assertEqual(own(b), [])

    def test_unflagged_or_ally_refused(self):
        rt = T.runtime(location=329)
        f = self.boss(rt, FIREMANE, boss=0, hunt=0)
        T.spawn(rt, f)
        self.assertEqual(own(f), [])
        g = self.boss(rt, FIREMANE, life=2, is_foe=0)
        T.spawn(rt, g)
        self.assertEqual(own(g), [])

    def test_boss_trial_refused(self):
        rt = T.runtime(location=1200)
        f = self.boss(rt, FIREMANE)
        T.spawn(rt, f)
        self.assertEqual(own(f), [])

    def test_crown_takes_another_slot(self):
        rt = T.runtime(location=329)
        rt.execute("L.crownTable = {}")
        f = self.boss(rt, FIREMANE, boss=0)
        f.unit.steals[3] = 0x3011
        T.spawn(rt, f)
        d = T.drops(f)
        self.assertEqual(d[0], 0x10A8)
        if 0x3011 in d:
            self.assertEqual(d.index(0x3011), 4)


class Table(unittest.TestCase):
    def test_counts_and_ranges(self):
        rt = T.runtime()
        kings = rt.eval('L.spoils.table.kings')
        self.assertEqual(sum(1 for _ in kings.keys()), 80)
        spoils = sorted(int(k.spoil) for k in kings.values())
        self.assertEqual(spoils, list(range(0x2118, 0x2168)))
        self.assertEqual(sorted(int(e) for e in kings.keys()), list(range(293, 373)))
        pieces = [int(k.piece) for k in kings.values() if k.piece]
        self.assertEqual(len(pieces), 80)
        self.assertEqual(len(set(pieces)), 80)


if __name__ == '__main__':
    unittest.main()
