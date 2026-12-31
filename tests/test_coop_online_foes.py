"""A friend's game has the foes the host has: two fake games whose spawners decided differently, and the host's records between them."""
from __future__ import annotations

import ctypes
import random
import struct
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_online_world import ACTIVE, WORKING, World
from coop_session_support import Actor

ACTOR_BYTES, SLOT_BYTES, FIGHTS, PLACED, IN = 0xF50, 0x250, 0x10, 0x4000000, 4
ADDRESS, INT, UINT = ctypes.c_uint64, ctypes.c_int32, ctypes.c_uint32
KO = 1


class Calls(ctypes.Structure):
    _fields_ = [(name, ctypes.CFUNCTYPE(UINT if name == 'hidden' else None, *args)) for name, args in (
        ('use_group', (ADDRESS, INT, INT)), ('bind_group', (ADDRESS, ADDRESS, UINT, UINT)), ('cancel', (ADDRESS, INT, INT)), ('start', (ADDRESS,)),
        ('reset_slot', (ADDRESS,)), ('removed', (ADDRESS, INT)), ('despawn', (ADDRESS, INT)),
        ('rise', (ADDRESS,)), ('unmask', (ADDRESS,)), ('hidden', (ADDRESS,)), ('show', (ADDRESS, ctypes.c_uint8)))]


class Field(World):
    """A world whose foes stand in the slots of spawners. The list of spawners and their slots is the area's, so every game has the same."""

    def __init__(self, dll, spawners: list[list[int]], seed: int):
        super().__init__(dll, foes=0, seed=seed)
        self.spawners, self.log, self.group = spawners, [], {}
        img = self.image
        self.first, self.slots, self.registries = img.alloc(ACTOR_BYTES * 32, page=True), img.alloc(SLOT_BYTES * 64), 0x2098E10
        for at, form, value in ((0x208E688, '<Q', self.first), (0x208E6A0, '<I', 32), (0x208E690, '<Q', self.slots),
                                (self.registries + 0x288, '<Q', img.alloc(64))):
            img.put_global(at, struct.pack(form, value))
        for k, slots in enumerate(spawners):
            body = self.names[20 + k] = Actor(img, 20 + k, 0xFF)
            at = self.first + k * ACTOR_BYTES
            img.put(at, ctypes.string_at(body.actor, ACTOR_BYTES))
            body.actor = at
            names = img.alloc(16)
            img.put(names, bytes([len(slots), *slots]))
            for where, value in ((body.entry + 0x30, at), (body.root + 0x30, at), (at + 0x40, names), (at, ACTIVE), (at + 0x698, 0)):
                img.p64(where, value)
            img.p8(body.root + 0x15, 1)
        self.calls = Calls(*(form(getattr(self, name)) for name, form in Calls._fields_))
        self.generation = 0

    def index_of(self, thread: int) -> int:
        return next(i for i, b in self.names.items() if b.root == thread)

    def comes(self, k: int, group: int, at: list, **values):
        """What the entry function of a group does: its unit stands in the slot, new."""
        body, slot = self.names[20 + k], self.spawners[k][group]
        self.generation += 1
        self.image.p64(body.actor + 0x698, body.battle)
        self.add(20 + k, foe=200 + slot // 2, generation=self.generation)
        self.image.p64(body.actor, ACTIVE | FIGHTS | IN)
        self.image.p8(body.actor + 0x57, group)
        self.image.p8(body.battle + 5, 1)
        self.image.p64(body.actor + 0x6A0, self.slots + slot * SLOT_BYTES)
        self.set(20 + k, at=at, **values)

    def goes(self, k: int):
        self.remove(20 + k)
        self.image.p64(self.names[20 + k].actor, ACTIVE)
        self.image.p64(self.names[20 + k].actor + 0x698, 0)

    def use_group(self, thread, group, keep):
        self.group[thread] = group
        self.log.append(('group', keep))

    def bind_group(self, registry, thread, kind, group):
        self.log.append(('bind', registry == self.image.va(self.registries) + 0x288, kind, group == self.group[thread]))

    def cancel(self, thread, level, how):
        self.log.append(('cancel', level, how))

    def start(self, thread):
        k = self.index_of(thread) - 20
        slot = self.slots + self.spawners[k][self.group[thread]] * SLOT_BYTES
        assert struct.unpack('<Q', ctypes.string_at(self.names[20 + k].actor, 8))[0] & PLACED
        now, home = (list(struct.unpack('<3f', ctypes.string_at(slot + at, 12))) for at in (0x50, 0x60))
        assert now == home
        self.log.append(('start',))
        self.comes(k, self.group[thread], now)

    def reset_slot(self, slot):
        self.log.append(('reset',))

    def removed(self, actor, by):
        assert by == 1 and ctypes.string_at(struct.unpack('<Q', ctypes.string_at(actor + 0x6A0, 8))[0], 1)[0] & 1, 'marked as left, not as beaten'
        self.goes((actor - self.first) // ACTOR_BYTES)
        self.log.append(('removed',))

    def despawn(self, actor, keep):
        self.log.append(('despawn', keep))

    def cover(self, k: int, bits: int | None = None) -> int:
        at = struct.unpack('<Q', ctypes.string_at(self.names[20 + k].actor + 0x6A0, 8))[0]
        if bits is not None:
            self.image.p32(at, bits)
        return struct.unpack('<I', ctypes.string_at(at, 4))[0]

    def rise(self, actor):
        k = (actor - self.first) // ACTOR_BYTES
        self.log.append(('rise', k))
        self.cover(k, self.cover(k) & ~0x48)

    def unmask(self, thread):
        k = self.index_of(thread) - 20
        self.log.append(('unmask', k))
        self.cover(k, self.cover(k) & ~0x20)

    def hidden(self, actor):
        return 0

    def show(self, thread, on):
        self.log.append(('show', self.index_of(thread) - 20, on))

    def foes(self) -> dict[int, list]:
        """{slot: place} of everybody who stands."""
        out = {}
        for i, u in self.units.items():
            if i >= 20 and u['hp'] and not u['timed'] & KO:
                group = ctypes.string_at(self.names[i].actor + 0x57, 1)[0]
                out[self.spawners[i - 20][group]] = list(u['at'])
        return out


@native_test
class FoesTest(unittest.TestCase):
    SPAWNERS = [[0], [1], [2, 3], [4], [5, 6, 7], [8], [9], [10, 11], [12], [13]]
    ENTRY = [('reset',), ('group', -1), *(('bind', True, k, True) for k in (0, 1, 4, 2, 3)), *(('cancel', n, 3) for n in (2, 1, 0)), ('start',)]

    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))
        self.dll.ILCT_MirrorClear()
        self.now = 1000

    def games(self, seed: int = 1) -> tuple[Field, Field]:
        r = self.random = random.Random(seed)
        out = Field(self.dll, self.SPAWNERS, seed), Field(self.dll, self.SPAWNERS, seed)
        for world in out:
            self.addCleanup(world.image.close)
        return out

    def place(self) -> list:
        return [float(self.random.randrange(-200, 200)) for _ in range(3)]

    def some_come(self, world: Field, share: float = 0.5):
        for k, slots in enumerate(self.SPAWNERS):
            if 20 + k not in world.units and self.random.random() < share:
                world.comes(k, self.random.randrange(len(slots)), self.place())

    def play(self, host: Field, friend: Field, seconds: float, most: int = 0) -> list:
        """Both games run. Out: foes here, missing, extra after the last step."""
        out = (ctypes.c_uint32 * 11)()
        for _ in range(round(seconds * 20)):
            self.now += 50
            self.assertEqual(self.dll.ILCT_MirrorHear(ctypes.c_uint64(host.image.base), ctypes.c_uint64(self.now)), 1)
            self.assertEqual(self.dll.ILCT_MirrorStep(ctypes.c_uint64(friend.image.base), out), 1)
            before = len(friend.units)
            self.dll.ILCT_FoesStep(ctypes.c_uint64(friend.image.base), ctypes.byref(friend.calls), ctypes.c_uint64(self.now))
            self.assertLessEqual(len(friend.units) - before, 4, 'models load a few at a time')
            for body in list(friend.names.values()):
                self.dll.ILCT_FoesUpdated(ctypes.c_uint64(body.root))
        return list(out[:3])

    def test_the_friend_sees_the_hosts_foes_at_their_places(self):
        for seed in range(8):
            with self.subTest(seed=seed):
                self.dll.ILCT_MirrorClear()
                host, friend = self.games(seed)
                self.some_come(host)
                self.some_come(friend)
                self.assertNotEqual(host.foes().keys(), friend.foes().keys(), 'each game decided for itself')
                self.assertNotEqual(self.play(host, friend, 0.05)[1:], [0, 0])
                stood = friend.foes().keys() & host.foes().keys()
                for _ in range(12):
                    self.play(host, friend, 3)
                    n = self.play(host, friend, 0.1)
                    theirs, ours = host.foes(), friend.foes()
                    self.assertEqual((n[1:], ours.keys()), ([0, 0], theirs.keys()))
                    self.assertEqual({s: ours[s] for s in ours if s not in stood}, {s: theirs[s] for s in ours if s not in stood})
                    for k in range(len(self.SPAWNERS)):
                        if 20 + k in host.units and self.random.random() < 0.3:
                            host.goes(k)
                    self.now += 10000
                    stood = friend.foes().keys()   # they walk there instead
                    self.some_come(host, 0.2)

    def test_the_way_in_is_the_scripts_own(self):
        host, friend = self.games()
        host.comes(4, 1, [3.0, 4.0, 5.0])
        self.play(host, friend, 1)
        self.assertEqual((friend.log, friend.foes()), (self.ENTRY, {6: [3.0, 4.0, 5.0]}))

    def test_a_foe_that_waits_unseen_shows_itself_when_the_hosts_did(self):
        for bits, shown in ((0x40, ('rise', 0)), (0x08, ('rise', 0)), (0x10, ('show', 0, 1)), (0x20, ('unmask', 0))):
            with self.subTest(bits=hex(bits)):
                self.dll.ILCT_MirrorClear()
                host, friend = self.games()
                for world in (host, friend):
                    world.comes(0, 0, [1.0, 2.0, 3.0])
                    world.cover(0, bits)
                self.play(host, friend, 2)
                self.assertEqual((friend.log, friend.cover(0)), ([], bits), 'both wait')
                host.cover(0, 0)
                self.play(host, friend, 2)
                self.assertEqual((friend.log, friend.cover(0)), ([shown], 0))

    def test_the_friend_has_the_hosts_chests(self):
        host, _ = self.games()
        area, last, comes, step = 77, ctypes.c_uint64(), self.dll.ILCT_ChestComes, self.dll.ILCT_ChestsStep
        comes.argtypes = [UINT, ctypes.c_uint8, ADDRESS]

        def rolled(stands: int, by: int, other=(5, 0xFF, 0xFF)):
            host.image.put_global(0x2EC3E60, struct.pack('<9I', *other, area, stands, by, 0, 0, 0))
            self.now += 5000
            self.assertEqual(self.dll.ILCT_MirrorHear(ctypes.c_uint64(host.image.base), ctypes.c_uint64(self.now)), 1)

        self.assertEqual([comes(1, n, 0x100 + n) for n in (0, 1)], [1, 1], 'nothing heard yet: they stand')
        host.image.put_global(WORKING + 0x1244, struct.pack('<I', area))
        rolled(0b10110, 0b00111)
        self.assertEqual((step(1, ctypes.byref(last)), last.value), (1, 0x100), 'number 1 and 2 stand, 4 is of an older area')
        self.assertEqual([comes(2, n, 0x200 + n) for n in range(5)], [0, 1, 1, 0, 0])
        self.assertEqual(step(2, ctypes.byref(last)), 0)
        rolled(0b00100, 0b00111)
        self.assertEqual((step(2, ctypes.byref(last)), last.value, step(2, ctypes.byref(last))), (1, 0x201, 0), 'the host opened it: once')

    def test_what_the_hosts_scripts_know_stands_on_the_friends_foe(self):
        host, friend = self.games()
        for world in (host, friend):
            world.comes(0, 0, [1.0, 2.0, 3.0])
        self.play(host, friend, 1)
        theirs, ours = (struct.unpack('<I', ctypes.string_at(w.names[20].actor + 0x08, 4))[0] for w in (host, friend))
        out = (ctypes.c_uint32 * 4)()
        self.dll.ILCT_MarksGiven(theirs, 15, 1)
        self.play(host, friend, 0.05)
        self.dll.ILCT_MarksShown(ctypes.c_uint64(self.now), out)
        self.assertEqual(list(out), [1, ours, 15, 5])
        self.dll.ILCT_MarksGiven(0, 0, 2)
        self.play(host, friend, 0.05)
        self.dll.ILCT_MarksShown(ctypes.c_uint64(self.now), out)
        self.assertEqual(out[0], 0, 'gone there, gone here')

    def test_the_friend_has_the_hosts_traps(self):
        area, history, note, log = 77, 0x2EC3EA0, 0x22BE948, []
        host, friend = self.games()
        for world, stand in ((host, 0b0111), (friend, 0b1010)):
            rows = struct.pack('<9I2i', 5, 0xFF, 0, area, stand, 0, 0, 0, 0, 2, 2)
            world.image.put_global(history, rows)
            world.image.put_global(WORKING + 0x1244, struct.pack('<I', area))
        traps = friend.image.alloc(64)
        friend.image.put(traps, struct.pack('<5I', 4, 32, 36, 40, 44) + bytes(12) + struct.pack('<8h', 10, 20, -30, 40, 50, -60, 70, 80))
        friend.image.put_global(note, struct.pack('<Q', traps))
        friend.image.put_global(note - 4, struct.pack('<I', 0))
        own = [traps]

        def keep(ring, where, stand):
            self.assertEqual((ring, where), (friend.image.va(history), area))
            friend.image.p32(ring + 16, stand)
            log.append(('stand', stand))
            return 1

        types = (ctypes.CFUNCTYPE(ADDRESS, INT, UINT), ctypes.CFUNCTYPE(None, INT, ctypes.c_float, ctypes.c_float),
                 ctypes.CFUNCTYPE(None, INT, UINT), ctypes.CFUNCTYPE(ADDRESS, ADDRESS, UINT, UINT))
        calls = (ctypes.c_void_p * 4)()
        kept = [form(f) for form, f in zip(types, (lambda registry, block: own[0], lambda i, x, z: log.append(('place', i, x, z)),
                                                  lambda i, face: log.append(('face', i, face)), keep))]
        for i, call in enumerate(kept):
            calls[i] = ctypes.cast(call, ctypes.c_void_p).value

        def step() -> list:
            log.clear()
            self.now += 5000
            self.dll.ILCT_MirrorHear(ctypes.c_uint64(host.image.base), ctypes.c_uint64(self.now))
            for _ in range(3):
                self.dll.ILCT_TrapsStep(ctypes.c_uint64(friend.image.base), calls)
            return list(log)

        own[0] = traps + 8
        self.assertEqual(step(), [], 'the list is still that of the last area')
        own[0] = traps
        self.assertEqual(step(), [('place', 0, 1.0, 2.0), ('face', 0, 2), ('place', 2, 5.0, -6.0), ('face', 2, 2), ('face', 3, 2), ('stand', 0b0111)])
        host.image.put_global(history + 16, struct.pack('<I', 0b0101))
        self.assertEqual(step(), [('face', 1, 3), ('stand', 0b0101)], 'it went off: once')
        self.assertEqual(step(), [])

    def test_who_falls_is_left_to_the_game(self):
        host, friend = self.games()
        for world in (host, friend):
            world.comes(0, 0, [1.0, 2.0, 3.0])
        friend.comes(1, 0, [1.0, 2.0, 3.0], timed=KO, hp=0)
        host.comes(3, 0, [1.0, 2.0, 3.0], timed=KO, hp=0)
        self.play(host, friend, 5)
        self.assertEqual(friend.log, [], 'neither the fallen here nor the fallen there')
        host.goes(0)
        self.play(host, friend, 0.8)
        self.assertEqual(friend.log, [])
        self.play(host, friend, 1)
        self.assertEqual(friend.log, [('removed',), ('despawn', 0)])

    def test_a_foe_that_never_comes_is_not_asked_for_without_end(self):
        host, friend = self.games()
        host.comes(0, 0, [1.0, 2.0, 3.0])
        started = []
        friend.calls.start = type(friend.calls.start)(lambda thread: started.append(self.now))
        self.play(host, friend, 100)
        self.assertEqual(len(started), 5)
        self.assertTrue(all(b - a >= 10000 for a, b in zip(started, started[1:])), started)


if __name__ == '__main__':
    unittest.main()
