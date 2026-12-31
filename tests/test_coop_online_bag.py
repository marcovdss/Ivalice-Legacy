"""What the party owns: a friend's game takes the host's bag and gil, and puts back what it changed by itself."""
from __future__ import annotations

import ctypes
import struct
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_online_world import World

U64, PARTY_DATA, BAG, BAG_BYTES = ctypes.c_uint64, 0x2092758, 0x4748, 0x83C
COUNTS = {0x0000: 0x4748, 0x1000: 0x47C8, 0x2000: 0x4B10}
BITS = {0x3000: 0x4F10, 0x4000: 0x4F1C, 0x6000: 0x4F20, 0x8000: 0x4F40, 0xC000: 0x4F80}
ADD = ctypes.CFUNCTYPE(ctypes.c_int32, ctypes.c_uint16, *[ctypes.c_int32] * 4)


@native_test
class BagTest(unittest.TestCase):
    def setUp(self):
        self.dll = d = ctypes.WinDLL(str(coop_dll()))
        d.ILCT_MirrorHear.argtypes = [U64, U64]
        d.ILCT_BagFollow.argtypes = [U64, ADD, U64]
        self.host, self.friend, self.now, self.calls = World(d, foes=0), World(d, foes=0, seed=2), 1000, []
        self.purse, self.add = {}, ADD(self.adds)
        for w in (self.host, self.friend):
            self.addCleanup(w.image.close)
            self.purse[w] = w.image.alloc(0x20)
            w.image.put_global(PARTY_DATA, struct.pack('<Q', self.purse[w]))
            w.image.put(w.game.battle + BAG, bytes(BAG_BYTES))
        d.ILCT_MirrorClear()
        d.ILCT_BagSkip()
        self.addCleanup(d.ILCT_BagSkip)

    def put(self, w: World, item: int, amount: int, worn: int = 0):
        kind, n = item & 0xF000, item & 0xFFF
        if kind in COUNTS:
            w.image.put(w.game.battle + COUNTS[kind] + 2 * n, struct.pack('<H', worn << 10 | amount))
            return
        at = w.game.battle + BITS[kind] + n // 8
        old = ctypes.string_at(at, 1)[0]
        w.image.p8(at, old & ~(1 << n % 8) | amount << n % 8)

    def gil(self, w: World, amount: int | None = None) -> int:
        if amount is not None:
            w.image.put(self.purse[w] + 8, struct.pack('<I', amount))
        return struct.unpack('<I', ctypes.string_at(self.purse[w] + 8, 4))[0]

    def adds(self, item: int, amount: int, absolute: int, mode: int, flags: int) -> int:
        """0x3008A0 with an amount instead of a change: at most 99, and never less than what is worn."""
        self.assertEqual((absolute, mode, flags), (1, 1, 0))
        self.calls.append((item, amount))
        worn = 0
        if item & 0xF000 in COUNTS:
            worn = struct.unpack('<H', ctypes.string_at(self.friend.game.battle + COUNTS[item & 0xF000] + 2 * (item & 0xFFF), 2))[0] >> 10
        self.put(self.friend, item, max(min(amount, 99), worn), worn)
        return amount

    def step(self) -> list:
        self.now += 400
        self.calls.clear()
        self.assertTrue(self.dll.ILCT_MirrorHear(self.host.image.base, self.now))
        self.dll.ILCT_BagFollow(self.friend.image.base, self.add, self.now)
        return sorted(self.calls)

    def test_the_bag_and_the_gil_are_the_hosts(self):
        first = {0x0000: 9, 0x003F: 1, 0x1001: 3, 0x11A3: 1, 0x2000: 40, 0x21FF: 2, 0x3050: 1, 0x4017: 1, 0x60FF: 1, 0x8000: 1, 0x81FF: 1, 0xC01F: 1}
        for item, n in first.items():
            self.put(self.host, item, n)
        self.put(self.friend, 0x0005, 7)
        self.gil(self.host, 1234)
        self.assertEqual(self.step(), sorted([*first.items(), (0x0005, 0)]))
        self.assertEqual(self.gil(self.friend), 1234)
        self.assertEqual(ctypes.string_at(self.friend.game.battle + BAG, BAG_BYTES), ctypes.string_at(self.host.game.battle + BAG, BAG_BYTES))
        self.assertEqual(self.step(), [])
        self.put(self.host, 0x0000, 8)
        self.put(self.host, 0x60FF, 0)
        self.gil(self.host, 1000)
        self.assertEqual((self.step(), self.gil(self.friend)), ([(0x0000, 8), (0x60FF, 0)], 1000))

    def test_more_than_one_message_holds(self):
        for n in range(420):
            self.put(self.host, 0x1000 + n, 1 + n % 99)
        self.assertEqual(len(self.step()), 420)
        self.assertEqual(self.step(), [])

    def test_what_the_friends_game_changed_itself_comes_back(self):
        self.put(self.host, 0x0001, 5)
        self.step()
        self.put(self.friend, 0x0001, 4)
        self.gil(self.friend, 77)
        self.assertEqual((self.step(), self.gil(self.friend)), ([(0x0001, 5)], 0))

    def test_what_cannot_be_done_is_tried_once(self):
        self.put(self.host, 0x1002, 1)
        self.put(self.friend, 0x1002, 2, worn=2)
        self.assertEqual([self.step(), self.step(), self.step()], [[(0x1002, 1)], [], []])
        self.put(self.friend, 0x1002, 2, worn=1)
        self.assertEqual(self.step(), [(0x1002, 1)], 'the gear followed')


if __name__ == '__main__':
    unittest.main()
