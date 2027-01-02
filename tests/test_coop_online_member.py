"""What a member has grown into: a friend's game takes the host's level, base values, EXP, LP, licences and jobs."""
from __future__ import annotations

import ctypes
import struct
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_online_world import World

U64 = ctypes.c_uint64
BLOCKS = ((0x08, 6), (0x10, 17), (0x18C, 0x3A))


class Calls(ctypes.Structure):
    _fields_ = [('level_up', ctypes.CFUNCTYPE(None, U64, ctypes.c_int32, U64)), ('count_again', ctypes.CFUNCTYPE(U64, U64, ctypes.c_uint32))]


@native_test
class MemberTest(unittest.TestCase):
    def setUp(self):
        self.dll = d = ctypes.WinDLL(str(coop_dll()))
        d.ILCT_MirrorHear.argtypes = [U64, U64]
        d.ILCT_MemberFollow.argtypes = [U64, ctypes.c_void_p, ctypes.c_void_p]
        self.out = ctypes.create_string_buffer(1100)
        self.host, self.friend, self.now, self.calls = World(d, foes=0), World(d, foes=0, seed=2), 1000, []
        self.fns = Calls(Calls._fields_[0][1](self.level_up), Calls._fields_[1][1](lambda at, what: self.calls.append(('stats', self.level(at), what)) or 0))
        for w in (self.host, self.friend):
            self.addCleanup(w.image.close)
            for m in w.members:
                w.image.p8(self.at(w, m) + 5, 0)
                self.grow(w, m, level=10)
        d.ILCT_MirrorClear()
        d.ILCT_MemberSkip()
        self.addCleanup(d.ILCT_MemberSkip)

    @staticmethod
    def at(world: World, member: int) -> int:
        return world.game.battle + 8 + member * 0x1C8

    @staticmethod
    def level(at: int) -> int:
        return ctypes.string_at(at + 0x1C2, 1)[0]

    def grow(self, world: World, member: int, level: int, hp: int = 300, exp: int = 0, licences: bytes = b''):
        at = self.at(world, member)
        world.image.put(at + 8, struct.pack('<ih', hp, 40))
        world.image.put(at + 0x10, struct.pack('<4fB', 20, 21, 22, 23.5, 1))
        world.image.put(at + 0x18C, struct.pack('<ii46s4B', exp, 7, licences, level, 2, 0xFF, 0))

    def level_up(self, at: int, level: int, quiet: int):
        """The game's own growth is random."""
        self.calls.append(('level', self.level(at), level, quiet))
        self.friend.image.put(at + 8, struct.pack('<i', 9999))
        self.friend.image.p8(at + 0x1C2, level)

    def step(self) -> list:
        self.now += 300
        self.calls.clear()
        self.assertTrue(self.dll.ILCT_MirrorHear(self.host.image.base, self.now))
        self.dll.ILCT_MemberFollow(self.friend.image.base, ctypes.byref(self.fns), self.out)
        for m in self.host.members:
            for at, n in BLOCKS:
                mine, theirs = (ctypes.string_at(self.at(w, m) + at, n) for w in (self.friend, self.host))
                self.assertEqual(mine, theirs, (m, hex(at)))
        return list(self.calls)

    def test_a_level_is_shown_once_and_then_the_hosts_values_stand(self):
        self.assertEqual(self.step(), [], 'the same in both games')
        member = self.host.members[1]
        self.grow(self.host, member, level=12, hp=345, exp=5000, licences=b'\x81\x02')
        self.assertEqual(self.step(), [('level', 10, 12, 0), ('stats', 12, 0)])
        self.assertEqual(self.step(), [])
        self.grow(self.host, member, level=12, hp=345, exp=5100, licences=b'\x81\x02')
        self.assertEqual(self.step(), [], 'EXP alone counts nothing again')
        self.grow(self.host, member, level=12, hp=345, exp=5100, licences=b'\x81\x06')
        self.assertEqual(self.step(), [('stats', 12, 0)], 'a licence')
        self.grow(self.friend, member, level=12, hp=345, exp=5100, licences=b'\x81\x0E')
        follow = lambda: self.dll.ILCT_MemberFollow(self.friend.image.base, ctypes.byref(self.fns), self.out)
        asked = self.out.raw[:n] if (n := follow()) else b''
        self.assertEqual(asked, struct.pack('<BHH46s', 25, 48, member, b'\x00\x08'), 'the host is asked for what was bought here')
        self.assertEqual([follow() for _ in range(80)], [0] * 80, 'once, and it stays')
        self.assertEqual(ctypes.string_at(self.at(self.friend, member) + 0x194, 2), b'\x81\x0E')
        self.grow(self.host, member, level=12, hp=345, exp=5101, licences=b'\x81\x06')
        self.assertEqual(self.step(), [('stats', 12, 0)], 'the host said no: it goes back')

    def test_a_job_that_does_not_exist_never_comes_in(self):
        self.step()
        member = self.host.members[1]
        self.grow(self.host, member, level=11)
        self.host.image.put(self.at(self.host, member) + 0x1C3, bytes([0xC8, 5, 12]))
        self.now += 300
        self.assertTrue(self.dll.ILCT_MirrorHear(self.host.image.base, self.now))
        self.dll.ILCT_MemberFollow(self.friend.image.base, ctypes.byref(self.fns), self.out)
        self.assertEqual(ctypes.string_at(self.at(self.friend, member) + 0x1C2, 4), bytes([11, 2, 5, 0]))


if __name__ == '__main__':
    unittest.main()
