"""A friend's game takes over what the host's units have: two fake games side by side, and the host's records between them."""
from __future__ import annotations

import ctypes
import random
import struct
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_online_world import NONE, World

FIELDS = {'hp': (0x48, 'I'), 'hp_max': (0x24, 'I'), 'mp': (0x4C, 'h'), 'mp_max': (0x28, 'h'), 'mist': (0x06, 'h'), 'level': (0x1C2, 'B'),
          'timed': (0x64, 'I'), 'lasting': (0x3C, 'I')}
OUT = ('matched', 'missing', 'extra', 'take timed', 'take lasting', 'op 2', 'give timed', 'give lasting', 'wrong flags', 'no name', 'fell with HP')
KO = 1


@native_test
class MirrorTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))
        self.dll.ILCT_MirrorClear()
        self.now = 1000

    def worlds(self, foes: int = 8, seed: int = 1) -> tuple[World, World]:
        """The friend's game lists the same units in another order, with other handles, and a few metres off."""
        r = random.Random(seed)
        host, friend = World(self.dll, foes=foes, seed=seed), World(self.dll, foes=0, seed=seed)
        for world in (host, friend):
            self.addCleanup(world.image.close)
        theirs = [i for i in host.units if i >= 10]
        r.shuffle(theirs)
        for k, i in enumerate(theirs):
            u = host.units[i]
            self.foe(friend, 40 + k, u['foe'], u['copy'], [v + r.uniform(-3, 3) for v in u['at']])
        return host, friend

    @staticmethod
    def foe(world: World, index: int, foe: int, copy: int, at: list) -> int:
        number = world.add(index, foe=foe)
        world.units[index]['copy'] = copy
        world.image.p32(world.names[index].root + 0x100, copy)
        world.set(index, at=at)
        return number

    def step(self, host: World, friend: World, ms: int = 100, expect: int = 1) -> dict:
        self.now += ms
        self.assertEqual(self.dll.ILCT_MirrorHear(ctypes.c_uint64(host.image.base), ctypes.c_uint64(self.now)), 1)
        return self.apply(friend, expect)

    def apply(self, friend: World, expect: int = 1) -> dict:
        out = (ctypes.c_uint32 * 11)()
        self.assertEqual(self.dll.ILCT_MirrorStep(ctypes.c_uint64(friend.image.base), out), expect)
        n = dict(zip(OUT, out))
        self.assertEqual((n['wrong flags'], n['op 2']), (0, 0))
        return n

    @staticmethod
    def record(world: World, index: int) -> dict:
        rec = world.names[index].battle
        values = {n: struct.unpack('<' + form, ctypes.string_at(rec + at, struct.calcsize(form)))[0] for n, (at, form) in FIELDS.items()}
        return {**values, 'left': struct.unpack('<32i', ctypes.string_at(rec + 0xBC, 128))}

    def partner(self, host: World, friend: World, index: int) -> int | None:
        number = self.dll.ILCT_MirrorOf(ctypes.c_uint64(friend.names[index].actor))
        return next((i for i, u in host.units.items() if u['number'] == number), None)

    def same(self, host: World, friend: World) -> int:
        pairs = 0
        for index in friend.units:
            theirs = self.partner(host, friend, index)
            if theirs is None:
                continue
            pairs += 1
            want, got = self.record(host, theirs), self.record(friend, index)
            for i in range(32):
                if want['timed'] >> i & 1:
                    self.assertTrue(0 <= max(want['left'][i], 0) - got['left'][i] <= 1, (i, want['left'][i], got['left'][i]))
            self.assertEqual({n: got[n] for n in FIELDS}, {n: want[n] for n in FIELDS})
        return pairs

    def test_a_fight_reaches_the_friend(self):
        for seed in range(6):
            with self.subTest(seed=seed):
                self.dll.ILCT_MirrorClear()
                host, friend = self.worlds(foes=10, seed=seed)
                n = self.step(host, friend)
                self.assertEqual((n['matched'], n['missing'], n['extra']), (13, 0, 0))
                for _ in range(60):
                    host.fight(12)
                    n = self.step(host, friend)
                    self.assertEqual(n['matched'] + n['missing'], len(host.units))
                    self.assertEqual(self.same(host, friend), n['matched'])
                self.assertGreaterEqual(n['matched'], 3)

    def test_who_is_whom(self):
        host, friend = World(self.dll, foes=0), World(self.dll, foes=0)
        for world in (host, friend):
            self.addCleanup(world.image.close)
        wolves = {10: (1, [0, 0, 0]), 11: (2, [50, 0, 0]), 12: (3, [100, 0, 0])}
        for index, (copy, at) in wolves.items():
            self.foe(host, index, 70, copy, at)
        self.foe(host, 13, 71, 1, [0, 0, 1])
        for index, copy, at in ((30, 3, [1, 0, 0]), (31, 9, [90, 0, 0]), (32, 8, [55, 0, 0]), (33, 1, [0, 0, 1])):
            self.foe(friend, index, 70, copy, at)
        n = self.step(host, friend)
        self.assertEqual({i: self.partner(host, friend, i) for i in (30, 31, 32, 33)}, {30: 12, 33: 10, 32: 11, 31: None}, 'letter first, then distance')
        self.assertEqual((n['matched'], n['missing'], n['extra']), (6, 1, 1))
        self.assertEqual([self.partner(host, friend, i) for i in (1, 2, 3)], [1, 2, 3], 'the party by member')

    def test_a_pair_stays_a_pair(self):
        host, friend = self.worlds(foes=6)
        self.step(host, friend)
        pairs = {i: self.partner(host, friend, i) for i in friend.units}
        for i in list(host.units):
            host.set(i, at=[host.random.uniform(-500, 500) for _ in range(3)])
        self.step(host, friend)
        self.assertEqual({i: self.partner(host, friend, i) for i in friend.units}, pairs)
        gone = next(i for i in friend.units if i >= 40)
        theirs = friend.units[gone]
        friend.remove(gone)
        self.assertEqual(self.step(host, friend)['missing'], 1)
        self.foe(friend, 60, theirs['foe'], theirs['copy'], [400, 0, 400])
        self.assertEqual(self.step(host, friend)['missing'], 0)
        self.assertEqual(self.partner(host, friend, 60), pairs[gone])
        self.same(host, friend)

    def test_a_party_change_puts_somebody_else_into_the_same_body(self):
        host, friend = self.worlds(foes=2)
        self.assertEqual(self.step(host, friend)['matched'], 5)
        host.lead(0, 0, 5, 3)
        host.set(2, hp=777)
        self.now += 1000
        n = self.step(host, friend)
        self.assertEqual((n['matched'], n['missing'], n['extra']), (4, 1, 1))
        self.assertNotEqual(self.record(friend, 2)['hp'], 777, 'this body is still somebody else here')
        friend.lead(0, 0, 5, 3)
        self.assertEqual(self.step(host, friend)['matched'], 5)
        self.assertEqual(self.record(friend, 2)['hp'], 777)

    def test_nothing_new_writes_nothing(self):
        host, friend = self.worlds()
        host.set(10, timed=1 << 18, left=[3000] * 32)
        self.step(host, friend)
        before = friend.digest()
        n = self.apply(friend)
        self.assertEqual((friend.digest(), n['give timed'] + n['take timed'] + n['give lasting'] + n['take lasting']), (before, 0))

    def test_what_this_game_changes_is_put_back(self):
        host, friend = self.worlds()
        self.step(host, friend)
        friend.set(40, hp=3, mp_max=1, level=99)
        self.apply(friend)
        self.assertEqual(self.same(host, friend), 11)

    def test_a_fall_and_getting_up(self):
        host, friend = self.worlds()
        self.step(host, friend)
        self.dll.ILCT_MirrorFalls()
        host.set(1, hp=0, timed=KO, left=[0] * 32)
        n = self.step(host, friend)
        self.assertEqual((n['give timed'], n['fell with HP']), (1, 0), 'the HP is gone before the status falls')
        self.step(host, friend)
        self.assertEqual(self.dll.ILCT_MirrorFalls(), 1, 'the body falls once')
        self.same(host, friend)
        host.set(1, hp=250, timed=0)
        self.assertEqual(self.step(host, friend)['take timed'], 1)
        self.same(host, friend)

    def test_names_pop_up_only_for_what_happens_now(self):
        host, friend = self.worlds()
        host.set(10, timed=1 << 18 | 1 << 20, left=[3000] * 32)
        n = self.step(host, friend)
        self.assertEqual((n['give timed'], n['no name']), (2, 2), 'it was there before the friend came')
        host.set(10, timed=1 << 18 | 1 << 20 | 1 << 5)
        n = self.step(host, friend)
        self.assertEqual((n['give timed'], n['no name']), (1, 0))

    def test_another_place(self):
        host, friend = self.worlds()
        friend.go(940)
        before = friend.digest()
        self.assertEqual(self.step(host, friend, expect=0)['matched'], 0)
        self.assertEqual(friend.digest(), before)
        friend.go(346, loading=True)
        before = friend.digest()
        self.step(host, friend, expect=0)
        self.assertEqual(friend.digest(), before)
        friend.go(346)
        self.assertEqual(self.step(host, friend)['matched'], 11)

    def test_the_closest_pair_comes_first(self):
        """Against a slow search written another way."""
        for seed in range(40):
            self.dll.ILCT_MirrorClear()
            r = random.Random(seed)
            host, friend = World(self.dll, foes=0), World(self.dll, foes=0)
            for world, first, count in ((host, 10, r.randrange(1, 30)), (friend, 40, r.randrange(1, 30))):
                for k in range(count):
                    self.foe(world, first + k, 70 + r.randrange(3), r.randrange(4), [r.uniform(-90, 90) for _ in range(3)])
            left, free, want = {i for i in host.units if i >= 10}, {i for i in friend.units if i >= 40}, {}
            while True:
                pairs = []
                for i in left:
                    for k in free:
                        a, b = host.units[i], friend.units[k]
                        if a['foe'] == b['foe']:
                            pairs.append(((a['copy'] != b['copy']) * 1e6 + sum((x - y) ** 2 for x, y in zip(a['at'], b['at'])), i, k))
                if not pairs:
                    break
                _, i, k = min(pairs)
                want[k] = i
                left.discard(i)
                free.discard(k)
            self.step(host, friend)
            self.assertEqual({k: i for k in friend.units if k >= 40 and (i := self.partner(host, friend, k)) is not None}, want, seed)
            for world in (host, friend):
                world.image.close()

    def test_what_it_costs(self):
        host, friend = self.worlds(foes=60)
        self.step(host, friend)
        for what in ('everybody known', 'nobody known'):
            if what == 'nobody known':
                for i in [i for i in friend.units if i >= 40]:
                    self.foe(friend, i, 999, 1, [0, 0, 0])
            out = (ctypes.c_uint64 * 2)()
            self.dll.ILCT_MirrorCost(ctypes.c_uint64(friend.image.base), 1000, out)
            print(f'\nThe mirror over {len(friend.units)} units, {what}: mean {out[0] / 1000:.1f} us, worst {out[1] / 1000:.1f} us')
            self.assertLess(out[0] / 1000, 150)
        entering = []
        for _ in range(20):
            self.dll.ILCT_MirrorClear()
            host, friend = self.worlds(foes=60)
            self.dll.ILCT_MirrorHear(ctypes.c_uint64(host.image.base), ctypes.c_uint64(self.now))
            self.dll.ILCT_MirrorCost(ctypes.c_uint64(friend.image.base), 1, out)
            entering.append(out[1] / 1000)
        print(f'\nThe step that finds 63 units at once: {sorted(entering)[10]:.0f} us')
        self.assertLess(sorted(entering)[10], 500)


if __name__ == '__main__':
    unittest.main()
