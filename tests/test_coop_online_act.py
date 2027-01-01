"""A friend's units do what the host's do: two fake games side by side, each with a small copy of the game's action clock."""
from __future__ import annotations

import ctypes
import random
import struct
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_online_world import World

NONE, WAIT, WAITS = 0xFFFF, 0x4021, 0x4000
PAUSE, CHARGE, STRIKE, LAST = 1, 4, 5, 10


class Clock:
    """The phases of 0x304850 and the intake of 0x305AB0, for one unit."""

    def __init__(self, world: World, index: int, charge: float, seed: int = 0):
        self.random = random.Random(seed * 1000 + index)
        self.img, self.a, self.world, self.index = world.image, world.names[index].actor, world, index
        self.charge, self.held, self.strikes, self.began = charge, 0, [], []
        self.start(WAIT, 0)

    def get(self, at, kind):
        return kind.from_address(self.a + at).value

    action = property(lambda self: self.get(0x714, ctypes.c_uint16))
    target = property(lambda self: self.get(0x710, ctypes.c_uint32))
    phase = property(lambda self: self.get(0x6B4, ctypes.c_uint8))
    flags = property(lambda self: self.get(0, ctypes.c_uint64))

    def start(self, action, target):
        self.img.p16(self.a + 0x714, action)
        self.img.p32(self.a + 0x710, target)
        self.img.p8(self.a + 0x6B4, 0)

    def tick(self, now):
        action, phase = self.action, self.phase
        if self.flags & WAITS and (action > 0x21E or (phase < 9 and not self.get(0xBA4, ctypes.c_uint16) & 0x8000)):
            self.img.p64(self.a, self.flags & ~WAITS)
            self.start(self.get(0xBA0, ctypes.c_uint16), self.get(0xBB8, ctypes.c_uint32))
            self.began.append((self.action, self.target))
        elif action == NONE:
            self.start(WAIT, 0)
        elif action > 0x21E:
            return
        elif phase == 0:
            self.img.p32(self.a + 0x764, self.random.randrange(1500, 3000))
            self.img.p32(self.a + 0x760, 0)
            self.img.p32(self.a + 0x76C, int(self.charge * 100 * (action % 90)))
            self.img.p32(self.a + 0x768, 0)
            self.img.p8(self.a + 0x6B4, PAUSE)
        elif phase in (PAUSE, CHARGE) and self.get(at := 0x760 if phase == PAUSE else 0x768, ctypes.c_int32) < self.get(at + 4, ctypes.c_int32):
            self.img.p32(self.a + at, self.get(at, ctypes.c_int32) + 100)
        elif phase < STRIKE:
            self.img.p8(self.a + 0x6B4, phase + 1)
            if phase + 1 == STRIKE:
                self.strikes.append((now, action, self.target))
        elif phase < LAST:
            self.held += 1
            if self.held % 6 == 0:
                self.img.p8(self.a + 0x6B4, phase + 1)
        else:
            self.start(NONE, 0)


@native_test
class ActTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))
        self.dll.ILCT_MirrorClear()
        self.orders()
        self.host, self.friend = World(self.dll, foes=6, seed=3), World(self.dll, foes=0, seed=3)
        for world in (self.host, self.friend):
            self.addCleanup(world.image.close)
        self.twin = {i: i for i in self.host.units if i < 10}
        for i in [i for i in self.host.units if i >= 10]:
            u = self.host.units[i]
            self.friend.add(i + 30, foe=u['foe'])
            self.friend.image.p32(self.friend.names[i + 30].root + 0x100, u['copy'])
            self.friend.set(i + 30, at=u['at'])
            self.twin[i] = i + 30
        for world in (self.host, self.friend):
            for i in world.units:
                world.set(i, timed=0, lasting=0, hp=500, hp_max=500)
        self.now = 1000

    def orders(self) -> tuple[int, int]:
        out = (ctypes.c_uint32 * 2)()
        self.dll.ILCT_MirrorOrders(out)
        return out[0], out[1]

    def clocks(self, charge: float) -> tuple[dict, dict]:
        return {i: Clock(self.host, i, 1.0) for i in self.host.units}, {i: Clock(self.friend, k, charge, 1) for i, k in self.twin.items()}

    def frame(self, ms: int = 17):
        self.now += ms
        self.assertEqual(self.dll.ILCT_MirrorHear(ctypes.c_uint64(self.host.image.base), ctypes.c_uint64(self.now)), 1)
        self.assertEqual(self.dll.ILCT_MirrorStep(ctypes.c_uint64(self.friend.image.base), (ctypes.c_uint32 * 11)()), 1)

    def named(self, index: int) -> int:
        """The friend's handle for the host's handle."""
        return self.friend.units[self.twin[index]]['number']

    def fight(self, charge: float, seed: int, frames: int = 4000, given_up: float = 0.002) -> dict:
        r = random.Random(seed)
        hosts, friends = self.clocks(charge)
        by_number = {self.host.units[i]['number']: i for i in self.host.units}
        self.frame()
        rest = {i: r.randrange(5, 90) for i in hosts}
        dropped = 0
        for frame in range(frames):
            for i, c in hosts.items():
                if c.action > 0x21E:
                    rest[i] -= 1
                    if rest[i] <= 0 and frame < frames - 400:
                        rest[i] = r.randrange(1, 60)
                        c.start(r.randrange(0, 0x21F), self.host.units[r.choice(list(hosts))]['number'])
                        continue
                elif c.phase <= CHARGE and r.random() < given_up:
                    dropped += 1
                    if r.random() < 0.5:
                        c.start(NONE, 0)
                    else:
                        c.start(r.randrange(0, 0x21F), self.host.units[r.choice(list(hosts))]['number'])
                    continue
                c.tick(frame)
            self.frame()
            for c in friends.values():
                c.tick(frame)
        out = {'told': 0, 'seen': 0, 'late': [], 'extra': 0, 'dropped': dropped}
        for i, c in hosts.items():
            left = [(t, a, self.named(by_number[g])) for t, a, g in c.strikes]
            out['told'] += len(left)
            for t, a, g in friends[i].strikes:
                k = next((k for k, x in enumerate(left) if x[1:] == (a, g)), None)
                if k is None:
                    out['extra'] += 1
                    continue
                out['seen'] += 1
                out['late'].append(t - left[k][0])
                del left[:k + 1]
        return out

    def test_a_fight(self):
        for name, charge in (('the same speed', 1.0), ('a slower friend', 1.6), ('a faster friend', 0.6)):
            for seed in range(3):
                with self.subTest(name, seed=seed):
                    self.dll.ILCT_MirrorClear()
                    out = self.fight(charge, seed)
                    self.assertGreater(out['told'], 150)
                    self.assertGreater(out['dropped'], 5)
                    self.assertGreaterEqual(out['seen'], out['told'] * 0.97)
                    self.assertEqual(out['extra'], 0, 'a stroke the host never made')
                    late = sorted(out['late'])
                    self.assertLessEqual(late[len(late) * 95 // 100], 6)
                    self.assertGreaterEqual(late[len(late) * 5 // 100], -6)
            print(f"\n{name}: {out['seen']} of {out['told']} strokes, {out['extra']} the host gave up, frames late: first {late[0]}, middle {late[len(late) // 2]}, last {late[-1]}")

    def test_an_order_is_given_once(self):
        hosts, friends = self.clocks(1.0)
        self.frame()
        hosts[1].start(5, self.host.units[10]['number'])
        self.orders()
        for _ in range(5):
            self.frame()
        self.assertEqual(self.orders(), (1, 0))
        friends[1].tick(0)
        self.assertEqual((friends[1].action, friends[1].target), (5, self.named(10)))
        for _ in range(5):
            self.frame()
        self.assertEqual(self.orders(), (0, 0))

    def test_the_same_attack_twice(self):
        hosts, friends = self.clocks(1.0)
        self.frame()
        for _ in range(3):
            hosts[1].start(5, self.host.units[10]['number'])
            for frame in range(200):
                hosts[1].tick(frame)
                self.frame()
                friends[1].tick(frame)
        self.assertEqual((len(hosts[1].strikes), len(friends[1].strikes)), (3, 3))

    def test_a_stroke_is_finished_and_a_charge_is_not(self):
        for phase, at_once in ((CHARGE, True), (7, False)):
            with self.subTest(phase=phase):
                self.dll.ILCT_MirrorClear()
                hosts, friends = self.clocks(1.0)
                self.frame()
                hosts[1].start(5, self.host.units[10]['number'])
                self.frame()
                friends[1].tick(0)
                self.friend.image.p8(friends[1].a + 0x6B4, phase)
                hosts[1].start(7, self.host.units[11]['number'])
                self.frame()
                friends[1].tick(1)
                self.assertEqual(friends[1].action, 7 if at_once else 5)

    def test_a_target_that_is_not_here(self):
        hosts, friends = self.clocks(1.0)
        self.friend.remove(self.twin[12])
        self.frame()
        hosts[1].start(5, self.host.units[12]['number'])
        self.orders()
        for _ in range(80):
            self.frame()
        self.assertEqual(self.orders(), (0, 0))
        self.assertEqual(friends[1].action, WAIT)

    def test_a_status_that_forbids_orders(self):
        """It wears off here a moment later: the order is tried again, for a second."""
        hosts, friends = self.clocks(1.0)
        self.frame()
        self.host.set(1, timed=1 << 3, left=[3000] * 32)
        self.now += 100
        self.frame()
        hosts[1].start(5, self.host.units[10]['number'])
        for _ in range(4):
            self.frame()
        self.assertFalse(friends[1].flags & WAITS)
        self.host.set(1, timed=0)
        self.now += 100
        self.frame()
        self.frame()
        self.assertTrue(friends[1].flags & WAITS)

    def own(self, charge: float = 1.0) -> tuple[Clock, Clock]:
        """Character 2 is this player's: its clock at the host and here."""
        hosts, friends = self.clocks(charge)
        self.dll.ILCT_MirrorSeat(1, 2, 0)
        self.friend.game.leader(2)
        self.frame()
        self.frame()
        return hosts[2], friends[2]

    def press(self, action: int, foe: int):
        number = lambda i: self.friend.units[i]['number']
        self.assertEqual(self.dll.ILCT_MirrorBegin(ctypes.c_uint64(self.friend.image.base), number(2), self.named(foe), action), 1)

    def hear_no(self):
        self.dll.ILCT_MirrorRefuse()
        self.dll.ILCT_MirrorOwn(ctypes.c_uint64(self.friend.image.base), ctypes.c_uint64(self.now), ctypes.create_string_buffer(1100))

    def test_an_own_order_charges_at_once_and_strikes_with_the_host(self):
        for late in (1, 9, 40):
            for again in (False, True):
                with self.subTest(late=late, again=again):
                    self.dll.ILCT_MirrorClear()
                    host, mine = self.own()
                    if again:   # the same attack was the last thing the host told
                        host.start(50, self.host.units[10]['number'])
                        for frame in range(-400, 0):
                            self.frame()
                            host.tick(frame)
                            mine.tick(frame)
                        self.assertEqual((len(host.strikes), len(mine.strikes)), (1, 1))
                    self.orders()
                    self.press(50, 10)
                    mine.tick(0)
                    self.assertEqual((mine.action, mine.target), (50, self.named(10)))
                    for frame in range(1, 300):
                        if frame == late:
                            host.start(50, self.host.units[10]['number'])
                        self.frame()
                        host.tick(frame)
                        mine.tick(frame)
                    self.assertEqual(self.orders(), (1, 0), 'ordered once')
                    self.assertEqual((len(host.strikes), len(mine.strikes)), (1 + again, 1 + again))
                    self.assertIn(mine.strikes[-1][0] - host.strikes[-1][0], range(0, 4))

    def test_an_own_order_the_host_does_not_take(self):
        for name, ends in (('refused', self.hear_no), ('not a word', lambda: [self.frame() for _ in range(130)])):
            with self.subTest(name):
                self.dll.ILCT_MirrorClear()
                _, mine = self.own()
                self.press(50, 10)
                for frame in range(60):
                    self.frame()
                    mine.tick(frame)
                self.assertEqual((mine.action, mine.strikes), (50, []))
                ends()
                self.frame()
                self.assertEqual((mine.action, mine.strikes), (WAIT, []))

    def test_an_own_order_behind_other_actions(self):
        host, mine = self.own()
        host.start(50, self.host.units[10]['number'])
        for frame in range(400):
            if frame == 20:
                self.press(5, 11)        # while the first one charges: it is not lost and the first one still waits for the host
            if frame == 24:
                self.host.image.p16(host.a + 0xBA0, 5)
                self.host.image.p16(host.a + 0xBA4, 0x8000)
                self.host.image.p32(host.a + 0xBB8, self.host.units[11]['number'])
                self.host.image.p64(host.a, host.flags | WAITS)
            self.frame()
            host.tick(frame)
            mine.tick(frame)
        self.assertEqual([s[1:] for s in host.strikes], [(50, self.host.units[10]['number']), (5, self.host.units[11]['number'])])
        self.assertEqual([s[1:] for s in mine.strikes], [(50, self.named(10)), (5, self.named(11))])
        for a, b in zip(host.strikes, mine.strikes):
            self.assertIn(b[0] - a[0], range(-3, 8))

    def test_the_hosts_unit_does_something_else_first(self):
        host, mine = self.own()
        self.press(50, 10)
        for frame in range(400):
            if frame == 3:
                host.start(7, self.host.units[12]['number'])
            if frame == 200:
                host.start(50, self.host.units[10]['number'])
            self.frame()
            host.tick(frame)
            mine.tick(frame)
        self.assertEqual([s[1:] for s in mine.strikes], [(7, self.named(12)), (50, self.named(10))])

    def test_a_class_skill_looks_as_it_does_at_the_host(self):
        alloc = ctypes.windll.kernel32.VirtualAlloc
        alloc.restype, alloc.argtypes = ctypes.c_void_p, [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32]
        rows = {}
        for world in (self.host, self.friend):
            rows[world] = next(filter(None, (alloc(at, 0x10000, 0x3000, 4) for at in range(0x20000000, 0x70000000, 0x1000000))))
            head = world.image.alloc(0x20)
            world.image.put(head, struct.pack('<IIHHI', 0, 0x220, 0x40, 0, rows[world]))
            world.image.put_global(0x2EBF138, struct.pack('<Q', head))
        look = lambda world, action: ctypes.c_uint16.from_address(rows[world] + 0x40 * action + 0x24)
        hosts, friends = self.clocks(1.0)
        self.frame()
        for action, told, want in ((0xD1, 138, 138), (0xD1, 31, 31), (0xD2, 0, 7), (0xD2, 5000, 7), (0x50, 138, 7)):
            with self.subTest(hex(action), told=told):
                look(self.friend, action).value = 7
                look(self.host, action).value = told
                hosts[1].start(action, self.host.units[10]['number'])
                self.frame()
                self.assertEqual(look(self.friend, action).value, want)
                for frame in range(300):
                    hosts[1].tick(frame)
                    self.frame()
                    friends[1].tick(frame)

    def test_somebody_who_comes_in_the_middle(self):
        hosts, friends = self.clocks(1.0)
        hosts[1].start(5, self.host.units[10]['number'])
        self.host.image.p8(hosts[1].a + 0x6B4, 7)
        hosts[2].start(6, self.host.units[11]['number'])
        self.orders()
        for _ in range(5):
            self.frame()
        self.assertEqual(self.orders(), (1, 0), 'the stroke is over before it could be seen, the charge is not')


if __name__ == '__main__':
    unittest.main()
