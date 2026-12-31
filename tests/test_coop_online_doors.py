"""Doors, gates and switches of a friend's area stand as the host's do: two fake maps and the host's records between them."""
from __future__ import annotations

import ctypes
import struct
import time
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_session_support import Image

ADDRESS, INT, UINT, FLOAT = ctypes.c_uint64, ctypes.c_int32, ctypes.c_uint32, ctypes.c_float
SURFACES, MODELS, PARTS_COUNT, PARTS, MOVERS, EFFECTS, EFFECT_BITS, OBJECTS = (
    0x209A3E0, 0x209A6C0, 0x2EBB6E0, 0x2EBB6F0, 0x2B5D080, 0x2091100, 0x2F8F23C, 0x2098E18)
WALL, TALK, NEVER = 32, 4, 0x30


class Calls(ctypes.Structure):
    _fields_ = [(name, ctypes.CFUNCTYPE(ctypes.c_uint64 if name == 'send' else None, *args)) for name, args in (
        ('range', (INT, FLOAT, FLOAT)), ('time', (INT, FLOAT)), ('repeat', (INT, UINT)), ('rate', (INT, FLOAT)), ('on', (INT, UINT)),
        ('play', (ctypes.c_uint8, INT)), ('stop', (INT,)), ('allow', (INT, INT)), ('allow_far', (INT, ctypes.c_uint8)),
        ('effect', (INT, INT, UINT)), ('send', (ctypes.c_uint16, INT)), ('sign', (ADDRESS, UINT)), ('no_sign', (ADDRESS, INT)), ('paths', ()))]


class Map:
    """What an area's scripts change, with the game's own setters. One door: wall 3, part 0, mover 0; a switch: object 5; a lamp: effect 2."""

    def __init__(self, parts: int = 4, objects: int = 40, movers: int = 3):
        img = self.image = Image()
        self.log, self.running, self.count = [], {}, parts
        self.parts, self.movers = img.alloc(0x50 * parts), img.alloc(0x40 + 0x16 * movers)
        for i in range(parts):
            img.p64(self.parts + 0x50 * i + 8, 1)
            self.write_part(i, 0.0, 60.0, 0.0, 0.0, 1)
        img.put(self.movers, struct.pack('<HHHHHHH', 1, 0, 0, 0x16, 100, 0, 0x10)[:14])
        img.p16(self.movers + 6, 0x16)
        img.p16(self.movers + 8, 100)
        img.p16(self.movers + 12, 0x20)
        img.put(self.movers + 0x20, struct.pack('<hhH', 1, movers, 0x40))
        for i in range(movers):
            img.put(self.mover(i), struct.pack('<Hh14xBB2x', 1, i, NEVER, 0x11 if i != 2 else 0))
        table = img.alloc(8 + 8 * objects)
        img.p32(table, objects)
        self.objects = [img.alloc(0x110) for _ in range(objects)]
        for i, at in enumerate(self.objects):
            img.p64(table + 8 + 8 * i, at)
        for at, form, values in ((SURFACES, '<160I', [0] * 160), (MODELS, '<2Q', (0, 0)), (PARTS_COUNT, '<I', (parts,)), (PARTS, '<Q', (self.parts,)),
                                 (MOVERS, '<Q', (self.movers,)), (EFFECTS, '<Q', (0,)), (EFFECT_BITS, '<64B', [3] * 64), (OBJECTS, '<Q', (table,))):
            img.put_global(at, struct.pack(form, *values))
        self.calls = Calls(*(form(getattr(self, name)) for name, form in Calls._fields_))

    def mover(self, i: int) -> int:
        return self.movers + 0x40 + 0x16 * i

    def write_part(self, i, start, end, rate, at, flags):
        self.image.put(self.parts + 0x50 * i + 0x38, struct.pack('<5fI', rate, start, end, at, 0.0, flags))

    def part(self, i: int) -> tuple:
        rate, start, end, at, _, flags = struct.unpack('<5fI', ctypes.string_at(self.parts + 0x50 * i + 0x38, 24))
        return start, end, rate, at, flags & 7

    def set_part(self, i, **values):
        now = dict(zip(('start', 'end', 'rate', 'at', 'flags'), self.part(i)))
        now.update(values)
        self.write_part(i, now['start'], now['end'], now['rate'], now['at'], now['flags'])

    def surface(self, group: int, bits: int | None = None, value: int = 0) -> tuple:
        at = self.image.va(SURFACES) + 8 * group
        if bits is not None:
            self.image.put(at, struct.pack('<II', bits, value))
        return struct.unpack('<II', ctypes.string_at(at, 8))

    def signs(self, i: int, value: int | None = None) -> int:
        if value is not None:
            self.image.p32(self.objects[i] + 0x1C, value)
        return struct.unpack('<I', ctypes.string_at(self.objects[i] + 0x1C, 4))[0]

    def frame(self, ticks: float = 1.0):
        """The game's own step: parts move on and end."""
        for i in range(self.count):
            start, end, rate, at, flags = self.part(i)
            if flags & 1 and rate and not flags & 4:
                at += rate * ticks
                if at >= end:
                    at, flags = (start, flags) if flags & 2 else (end, flags | 4)
                self.set_part(i, at=at, flags=flags)

    def range(self, i, start, end):
        self.set_part(i, start=start, end=end)
        self.log.append(('range', i))

    def time(self, i, at):
        self.set_part(i, at=at, flags=self.part(i)[4] & 3)

    def repeat(self, i, on):
        self.set_part(i, flags=self.part(i)[4] & 5 | on << 1)

    def rate(self, i, rate):
        self.set_part(i, rate=rate)

    def on(self, i, on):
        self.set_part(i, flags=self.part(i)[4] & 6 | on)

    def play(self, registry, i):
        self.log.append(('play', i))
        self.image.p8(self.mover(i) + 0x12, 0)
        start, end, *_ = self.part(i)
        self.write_part(i, start, end, 1.0, start, 1)

    def stop(self, i):
        self.log.append(('stop', i))
        self.rate(i, 0.0)

    def allow(self, i, on):
        self.image.p8(self.image.va(EFFECT_BITS) + i, 2 | (1 if on else 0))

    def allow_far(self, i, on):
        pass

    def effect(self, i, on, registry):
        self.log.append(('effect', i, on))
        if on:
            self.running[i] = 0
        else:
            self.running.pop(i, None)
        self.chain()

    def send(self, i, event):
        self.log.append(('send', i, event))
        self.running[i] = event
        self.chain()
        return 1

    def chain(self):
        first = 0
        for i, event in self.running.items():
            at = self.image.alloc(0x380)
            self.image.p16(at + 4, i)
            self.image.p64(at + 0x348, first)
            self.image.p8(at + 0x370, 1)
            self.image.p16(at + 0x378, 0x400 | event)
            first = at
        self.image.put_global(EFFECTS, struct.pack('<Q', first))

    def sign(self, at, kind):
        self.log.append(('sign', self.objects.index(at), kind))
        self.image.p32(at + 0x1C, struct.unpack('<I', ctypes.string_at(at + 0x1C, 4))[0] | 1 << kind)

    def no_sign(self, at, kind):
        self.log.append(('no sign', self.objects.index(at), kind))
        self.image.p32(at + 0x1C, struct.unpack('<I', ctypes.string_at(at + 0x1C, 4))[0] & ~(1 << kind))

    def paths(self):
        self.log.append(('paths',))

    def opens(self):
        """The host presses the switch."""
        self.surface(WALL + 3, 0b11, 0b01)
        self.signs(5, 0)
        self.play(0, 0)
        self.effect(2, 1, 0)
        self.send(2, 3)
        self.log.clear()


@native_test
class DoorsTest(unittest.TestCase):
    WORLDS = iter(range(1, 1000))

    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))
        self.dll.ILCT_MirrorClear()
        self.now, self.world = 1000, next(self.WORLDS)

    def map(self, **size) -> Map:
        out = Map(**size)
        self.addCleanup(out.image.close)
        out.signs(5, TALK)
        return out

    def hear(self, host: Map, fresh: bool = False) -> int:
        n = self.dll.ILCT_DoorsHear(ADDRESS(host.image.base), int(fresh))
        self.assertLess(n, 0x100, 'every record arrives whole')
        return n

    def run_both(self, host: Map, friend: Map, seconds: float):
        for _ in range(round(seconds * 10)):
            self.now += 100
            for m in (host, friend):
                m.frame()
            self.hear(host)
            self.dll.ILCT_DoorsStep(ADDRESS(friend.image.base), self.world, ctypes.byref(friend.calls), ADDRESS(self.now))

    def assert_open(self, m: Map):
        self.assertEqual(m.surface(WALL + 3), (0b11, 0b01), 'the wall lets everybody through')
        self.assertEqual(m.signs(5), 0, 'the switch asks no more')
        self.assertEqual(m.running, {2: 3}, 'the lamp burns')
        self.assertEqual(m.part(0)[3], 60.0, 'the gate is up')

    def test_a_door_the_host_opens_opens_for_the_friend(self):
        host, friend = self.map(), self.map()
        self.hear(host, True)
        self.run_both(host, friend, 5)
        self.assertEqual(friend.log, [], 'the same map: nothing to do')
        host.opens()
        self.run_both(host, friend, 0.2)
        self.assertEqual(friend.surface(WALL + 3), (0b11, 0b01))
        self.assertLess(friend.part(0)[3], 10.0, 'it moves as the host saw it')
        self.assertIn(('play', 0), friend.log, 'with its sound')
        self.run_both(host, friend, 8)
        self.assert_open(friend)
        self.assertEqual(friend.log.count(('play', 0)), 1)
        self.assertEqual(friend.log.count(('paths',)), 1)

    def test_a_friend_who_comes_later_finds_it_open(self):
        host, friend = self.map(), self.map()
        host.opens()
        for _ in range(100):
            host.frame()
        self.hear(host, True)
        self.run_both(host, friend, 0.3)
        self.assert_open(friend)
        self.assertNotIn(('play', 0), friend.log, 'no sound of what is long over')
        # The next area has the same numbers.
        self.world = next(self.WORLDS)
        self.run_both(host, again := self.map(), 0.3)
        self.assert_open(again)

    def test_a_door_that_shuts_again_and_a_lamp_that_goes_out(self):
        host, friend = self.map(), self.map()
        self.hear(host, True)
        self.run_both(host, friend, 4)
        host.opens()
        self.run_both(host, friend, 7)
        host.surface(WALL + 3, 0, 0)
        host.signs(5, TALK)
        host.write_part(0, 0.0, 60.0, 0.0, 0.0, 1)
        host.effect(2, 0, 0)
        self.run_both(host, friend, 2)
        self.assertEqual((friend.surface(WALL + 3), friend.signs(5), friend.running, friend.part(0)[3]), ((0, 0), TALK, {}, 0.0))

    def test_a_gate_that_moved_while_the_connection_was_lost(self):
        host, friend = self.map(), self.map()
        host.write_part(0, 0.0, 60.0, 0.0, 60.0, 1)
        self.hear(host, True)
        self.run_both(host, friend, 5)
        self.assertEqual(friend.part(0)[3], 60.0)
        self.dll.ILCT_MirrorClear()
        host.write_part(0, 0.0, 60.0, 0.0, 0.0, 1)
        self.hear(host, True)
        self.run_both(host, friend, 1)
        self.assertEqual(friend.part(0)[3], 0.0)

    def test_a_script_of_the_friends_own_area_does_not_fight_without_end(self):
        host, friend = self.map(), self.map()
        host.surface(WALL + 3, 1, 1)
        self.hear(host, True)
        for _ in range(100):
            friend.surface(WALL + 3, 1, 0)
            self.run_both(host, friend, 0.1)
        self.assertEqual(friend.log.count(('paths',)), 40)
        host.surface(WALL + 4, 1, 1)
        self.run_both(host, friend, 0.2)
        self.assertEqual((friend.surface(WALL + 3), friend.surface(WALL + 4)), ((1, 1), (1, 1)), 'news from the host counts again')

    def test_another_map_and_torn_memory_change_nothing_they_should_not(self):
        host, friend = self.map(), self.map(parts=3, objects=39)
        host.opens()
        self.hear(host, True)
        self.run_both(host, friend, 1)
        self.assertEqual((friend.part(0)[2], friend.signs(5)), (1.0 if ('play', 0) in friend.log else 0.0, TALK), 'numbers of another map')
        for at in (PARTS, MOVERS, EFFECTS, OBJECTS):
            friend.image.put_global(at, struct.pack('<Q', 0x10))
        self.run_both(host, friend, 1)
        friend.image.put_global(PARTS_COUNT, struct.pack('<I', 0xFFFFFFFF))
        self.run_both(host, friend, 1)

    def test_no_look_costs_a_frame(self):
        host, friend = self.map(parts=80, objects=250, movers=100), self.map(parts=80, objects=250, movers=100)
        self.hear(host, True)
        self.run_both(host, friend, 4)
        began = time.perf_counter()
        for _ in range(500):
            self.dll.ILCT_DoorsHear(ADDRESS(host.image.base), 0)
        hear = (time.perf_counter() - began) / 500 * 1e6
        began = time.perf_counter()
        for k in range(500):
            self.dll.ILCT_DoorsStep(ADDRESS(friend.image.base), self.world, ctypes.byref(friend.calls), ADDRESS(self.now + 100 * k + 100))
        step = (time.perf_counter() - began) / 500 * 1e6
        print(f'doors: host look {hear:.0f} us, friend look {step:.0f} us, ten times a second')
        self.assertLess(max(hear, step), 1000)


if __name__ == '__main__':
    unittest.main()
