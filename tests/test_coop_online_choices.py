"""Licences and gambits a friend chose, and the host's music: what the host's game lets through, and what a friend's game does."""
from __future__ import annotations

import ctypes
import struct
import unittest

from coop_native_support import native_test
from coop_online_support import coop_dll
from coop_online_world import World

U64, U32, U16, U8, I32 = ctypes.c_uint64, ctypes.c_uint32, ctypes.c_uint16, ctypes.c_uint8, ctypes.c_int32
LICENCES, SHEET = 25, 26
SHEETS, IN_USE, NOTHING = 0x5B10, 0x7370, 0xFFFF
TRACK, CHANGES, SLOTS = 0x215EF44, 0x22CBA58, 0x22CB9F0


def rec(kind: int, form: str, *values) -> bytes:
    body = struct.pack('<' + form, *values)
    return struct.pack('<BH', kind, len(body)) + body


def rows(*pairs) -> list[int]:
    return [v for pair in [*pairs, *[(NOTHING, NOTHING)] * (12 - len(pairs))] for v in pair]


class LicenceCalls(ctypes.Structure):
    _fields_ = [('state', ctypes.CFUNCTYPE(U8, U64, U32, U32)), ('buy', ctypes.CFUNCTYPE(None, U8, U16, U64))]


class MusicCalls(ctypes.Structure):
    _fields_ = [('change', ctypes.CFUNCTYPE(ctypes.c_int64, I32, I32, I32, I32, I32)), ('fade_out', ctypes.CFUNCTYPE(None, I32, I32, U8)),
                ('free_later', ctypes.CFUNCTYPE(None, I32, I32, I32)), ('free', ctypes.CFUNCTYPE(None, I32))]


@native_test
class ChoiceTest(unittest.TestCase):
    def setUp(self):
        self.dll = d = ctypes.WinDLL(str(coop_dll()))
        d.ILCT_MirrorHear.argtypes = [U64, U64]
        d.ILCT_ChoiceGrant.argtypes = [U64, ctypes.c_void_p, ctypes.c_void_p]
        d.ILCT_SheetsFollow.argtypes = [U64, ctypes.c_void_p, U64, ctypes.c_void_p]
        d.ILCT_LookWords.restype = U64
        d.ILCT_MusicFollow.argtypes = [U64, ctypes.c_void_p, U64]
        self.host, self.friend, self.now, self.calls = World(d, foes=0), World(d, foes=0, seed=2), 1000, []
        self.set = ctypes.CFUNCTYPE(U64, U8, ctypes.c_void_p)(self.sets)
        self.licences = LicenceCalls(LicenceCalls._fields_[0][1](lambda at, n, how: int(n in self.owned)), LicenceCalls._fields_[1][1](self.buys))
        self.music = MusicCalls(*[kind(lambda *a, n=name: self.calls.append((n, *a)) or 0) for name, kind in MusicCalls._fields_])
        self.owned, self.out = {3}, ctypes.create_string_buffer(1100)
        for w in (self.host, self.friend):
            self.addCleanup(w.image.close)
            w.image.put(w.game.battle + IN_USE, bytes(160))
            for m in w.members:
                w.image.p8(self.at(w, m) + 5, 0)
                w.image.p8(self.at(w, m) + 0x1C2, 10)
                for page in range(3):
                    self.sheet(w, m, page, rows((0x6001, 0x21)))
            # 40 conditions, and 64 licences of 5 LP each.
            table = w.image.alloc(0x200)
            w.image.put(table, struct.pack('<IIHHI', 0, 40, 32, 0, 0))
            w.image.put_global(0x2EBF0D8, struct.pack('<Q', table))
            nodes = w.image.alloc(0x800)
            w.image.put(nodes, struct.pack('<IIHHI', 0, 64, 24, 0, 0x10) + (b'\0' * 4 + b'\5' + b'\0' * 19) * 64)
            w.image.put_global(0x2EBF038, struct.pack('<Q', nodes))
            w.image.put_global(0x1F83530, struct.pack('<Q', nodes))
            self.plays(w, 5)
            w.image.put_global(CHANGES, bytes(8))
            w.image.put_global(SLOTS, bytes(96))
        d.ILCT_MirrorClear()
        d.ILCT_ChoiceClear()
        self.addCleanup(d.ILCT_ChoiceClear)
        self.addCleanup(d.ILCT_TestFriends, 0, 0, 0)

    @staticmethod
    def at(world: World, member: int) -> int:
        return world.game.battle + 8 + member * 0x1C8

    @staticmethod
    def sheet_at(world: World, member: int, page: int) -> int:
        return world.game.battle + SHEETS + (member * 3 + page) * 0x34

    def sheet(self, world: World, member: int, page: int, r: list[int], on: int = 1, slots: int = 4):
        world.image.put(self.sheet_at(world, member, page), struct.pack('<26H', *r, on, slots))

    def read(self, world: World, member: int) -> tuple:
        page = struct.unpack('<I', ctypes.string_at(world.game.battle + IN_USE + 4 * member, 4))[0]
        return page, list(struct.unpack('<26H', ctypes.string_at(self.sheet_at(world, member, page), 0x34)))

    def sets(self, member: int, what: int) -> int:
        """Only whose game is looked at is known here: the one that was called last."""
        page = struct.unpack('<I', ctypes.string_at(self.acting.game.battle + IN_USE + 4 * member, 4))[0]
        self.acting.image.put(self.sheet_at(self.acting, member, page), ctypes.string_at(what, 0x34))
        self.calls.append(('gambits', member))
        return 1

    def buys(self, member: int, licence: int, on: int):
        lp = self.at(self.host, member) + 0x190
        self.host.image.put(lp, struct.pack('<i', struct.unpack('<i', ctypes.string_at(lp, 4))[0] - 5))
        self.calls.append(('buys', member, licence, on))

    def plays(self, world: World, track: int):
        world.image.put_global(TRACK, struct.pack('<i', track))

    def grant(self, wish: bytes) -> list:
        self.calls.clear()
        self.acting = self.host
        self.assertEqual(self.dll.ILCT_ChoiceWish(0, wish, len(wish)), 1)
        self.dll.ILCT_ChoiceGrant(self.host.image.base, self.set, ctypes.byref(self.licences))
        return list(self.calls)

    def hear(self, times: int = 1):
        for _ in range(times):
            self.now += 300
            self.assertTrue(self.dll.ILCT_MirrorHear(self.host.image.base, self.now))

    def follow(self) -> bytes:
        self.acting = self.friend
        self.now += 300
        size = self.dll.ILCT_SheetsFollow(self.friend.image.base, self.set, self.now, self.out)
        return self.out.raw[:size]

    def test_a_licence_is_paid_for_and_never_on_credit(self):
        member = self.host.members[1]
        self.host.image.put(self.at(self.host, member) + 0x190, struct.pack('<i', 12))
        bits = lambda *n: sum(1 << i for i in n).to_bytes(46, 'little')
        self.assertEqual(self.grant(rec(LICENCES, 'H46s', member, bits(3, 9))), [('buys', member, 9, 1)], 'the one they have costs nothing')
        self.assertEqual(self.grant(rec(LICENCES, 'H46s', member, bits(10, 11))), [('buys', member, 10, 1)], 'the LP are for one')
        self.assertEqual(self.grant(rec(LICENCES, 'H46s', member, bits(200))), [], 'there is no such licence')
        self.assertEqual(self.grant(rec(LICENCES, 'H46s', 12, bits(9))), [], 'nobody with licences')

    def test_gambits_a_friend_set_count_and_nonsense_does_not(self):
        member = self.host.members[1]
        mine = rows((0x6002, 0x22), (0x6027, NOTHING))
        self.assertEqual(self.grant(rec(SHEET, 'HB26H', member, 2, *mine, 3, 12)), [('gambits', member)])
        self.assertEqual(self.read(self.host, member), (2, [*mine, 3, 4]), 'the number of rows is the host\'s')
        for bad in ((0x6028, 0x22), (0x5FFF, 0x22), (0x6001, 0xFFFE)):
            self.assertEqual(self.grant(rec(SHEET, 'HB26H', member, 0, *rows(bad), 1, 4)), [], bad)
        self.assertEqual(self.read(self.host, member)[0], 2)
        for page, slots in ((3, 4), (0, 13)):
            wish = rec(SHEET, 'HB26H', member, page, *mine, 3, slots)
            self.assertEqual(self.dll.ILCT_ChoiceWish(0, wish, len(wish)), 0)

    def test_a_friend_takes_the_hosts_gambits_and_tells_their_own(self):
        member = self.host.members[1]
        self.hear()
        self.assertEqual(self.follow(), b'')
        theirs = rows((0x6003, 0x23))
        self.sheet(self.host, member, 0, theirs)
        self.hear()
        self.assertEqual(self.follow(), b'')
        self.assertEqual(self.read(self.friend, member), (0, [*theirs, 1, 4]))
        mine = rows((0x6004, 0x24))
        self.sheet(self.friend, member, 0, mine)
        wish = self.follow()
        self.assertEqual(wish, rec(SHEET, 'HB26H', member, 0, *mine, 1, 4))
        self.assertEqual(self.follow(), b'', 'told once')
        self.grant(wish)
        self.hear()
        self.assertEqual((self.follow(), self.read(self.friend, member)), (b'', (0, [*mine, 1, 4])))

    def test_the_hosts_music_plays_here_once(self):
        def follow() -> list:
            self.calls.clear()
            self.now += 3000
            self.dll.ILCT_MusicFollow(self.friend.image.base, ctypes.byref(self.music), self.now)
            return list(self.calls)
        self.hear(4)
        self.assertEqual(follow(), [], 'the same in both games')
        self.plays(self.host, 74)
        self.hear(4)
        self.assertEqual(follow(), [('change', 74, 45, 1, 0x7F, 0)])
        self.friend.image.put_global(CHANGES, struct.pack('<Q', 64))
        self.assertEqual(follow(), [], 'it is on its way')
        self.friend.image.put_global(CHANGES, bytes(8))
        self.plays(self.friend, 74)
        self.assertEqual(follow(), [])
        self.plays(self.host, 80)
        self.hear(4)
        self.friend.image.put_global(SLOTS, b''.join(struct.pack('<BB22x', 5, t) for t in (74, 8, 9, 10)))
        self.assertEqual(follow(), [('free', 10), ('change', 80, 45, 1, 0x7F, 0)], 'every slot was full')
        self.plays(self.friend, 80)
        self.plays(self.host, -1)
        self.hear(6)
        self.assertEqual(follow(), [], 'silence between two tracks')
        self.hear(6)
        self.assertEqual(follow(), [('fade_out', 80, 45, 0), ('free_later', 80, 45, 1)])


    def test_the_hosts_rules_count_in_their_world_only(self):
        words = (U32 * 2062).from_address(self.dll.ILCT_LookWords())
        self.addCleanup(ctypes.memset, ctypes.addressof(words), 0, ctypes.sizeof(words))
        wanted, here, told, table, job_growth = 1930, 1931, 1932, 1934, 1
        words[wanted] = words[here] = 1
        words[table], words[table + 63] = 1, 1251
        self.hear()
        self.dll.ILCT_RulesShow()
        self.assertEqual((words[told], words[table + 64], words[table + 65], words[table + 127]), (1, 1, 0, 1251))
        self.assertEqual([self.dll.ILCT_RuleOn(job_growth, own) for own in (0, 1)], [0, 1], 'in the own world')
        words[0] = 1
        self.assertEqual([self.dll.ILCT_RuleOn(job_growth, own) for own in (0, 1)], [0, 0])
        self.assertEqual([self.dll.ILCT_RuleOn(2, own) for own in (0, 1)], [0, 1], 'the host told none')
        words[table] = 1001
        self.hear()
        self.dll.ILCT_RulesShow()
        self.assertEqual([self.dll.ILCT_RuleOn(job_growth, own) for own in (0, 1)], [1, 1])


if __name__ == '__main__':
    unittest.main()
