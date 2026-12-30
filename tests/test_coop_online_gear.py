"""Gear online: both games show what the host's game says, and a friend's own choice goes through the host's rules."""
from __future__ import annotations

import ctypes
import struct
import unittest

from coop_native_support import native_test
from coop_online_gear import ARROWS, BOW, CAP, FISTS, MAIL, NONE, RING, SHIELD, SWORD, Gear, between_frames
from coop_online_support import coop_dll
from coop_online_world import World

GEAR, NO_SLOT, MENU, TASK = 16, 0xFFFE, 0x2092734, 0x2EBF400
BAG = {SWORD: 2, SHIELD: 1, CAP: 1, BOW: 1, ARROWS: 1, MAIL: 1}
DRESSED = (SWORD, SHIELD, CAP, NONE, NONE)


@native_test
class GearTest(unittest.TestCase):
    """The host plays member 0, member 2 is the friend's."""

    def setUp(self):
        self.dll = d = ctypes.WinDLL(str(coop_dll()))
        for name, args in (('MirrorHear', (ctypes.c_uint64,) * 2), ('GearFollow', (ctypes.c_uint64, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_void_p)),
                           ('GearGrant', (ctypes.c_uint64, ctypes.c_void_p)), ('GearWish', (ctypes.c_uint32, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32)),
                           ('TestFriends', (ctypes.c_uint32,) * 3), ('SecondGear', (ctypes.c_uint64, ctypes.c_uint32))):
            getattr(d, f'ILCT_{name}').argtypes = args
        self.host, self.friend, self.now = World(d, foes=1), World(d, foes=1, seed=2), 1000
        self.games, self.kept = [], 1
        self.addCleanup(d.ILCT_SecondGear, 0, 0)
        self.addCleanup(d.ILCT_VisitAway, 0)
        for w in (self.host, self.friend):
            self.addCleanup(w.image.close)
            between_frames(w.image, w.game.battle)
            g = Gear(w.image, w.game.battle, {m: w.names[slot + 1].actor for slot, m in enumerate(w.members)}, BAG)
            for m in w.members:
                g.wears(m, *(DRESSED if m == 2 else (FISTS, NONE, NONE, NONE, NONE)))
            self.games.append(g)
        d.ILCT_MirrorClear()
        d.ILCT_GearClear()
        self.addCleanup(d.ILCT_GearClear)
        self.assertIsNone(self.step())

    def here(self, game: int):
        """Both games share one DLL here, and with it the place of the second accessories."""
        self.dll.ILCT_VisitAway(game)
        self.dll.ILCT_SecondGear(self.games[game].second, self.kept)

    def step(self):
        """The host tells, then the friend's game follows. Returns what the friend asks for."""
        self.now += 101
        out = ctypes.create_string_buffer(1100)
        self.here(0)
        self.assertTrue(self.dll.ILCT_MirrorHear(self.host.image.base, self.now))
        self.here(1)
        n = self.dll.ILCT_GearFollow(self.friend.image.base, ctypes.byref(self.games[1].fns), self.now, out)
        self.assertIn(n, (0, 17))
        self.games[1].loaded()
        return out.raw[:n] or None

    def asks(self, wish: bytes) -> int:
        """The host's answer. Returns who was refused."""
        self.assertEqual(self.dll.ILCT_GearWish(0, 1, wish, len(wish)), 1)
        self.here(0)
        self.dll.ILCT_GearGrant(self.host.image.base, ctypes.byref(self.games[0].fns))
        self.games[0].loaded()
        return self.dll.ILCT_TestFriends(0, 0, 0)

    def both(self, member: int = 2) -> list:
        return [g.wears(member) for g in self.games]

    def menu(self, world: World, open_: bool):
        world.image.put_global(MENU, struct.pack('<I', open_))

    def test_the_hosts_choice_is_seen_by_the_friend(self):
        host, friend = self.games
        friend.calls.clear()
        host.owned[RING] = 1   # found after the friend came: their bag has none
        for slot, item in ((0, BOW), (1, ARROWS), (3, MAIL), (4, RING)):
            host.put_on(2, slot, item)
        self.assertIsNone(self.step(), 'the host\'s change is no wish of the friend')
        self.assertEqual(self.both(), [[BOW, ARROWS, CAP, MAIL, RING]] * 2)
        body = friend.bodies[2]
        self.assertEqual(friend.calls, [('stats', 2, 0x97), ('changed', body), ('bodies',)])
        self.assertEqual({i: friend.spare(i) for i in (*BAG, RING)}, {SWORD: 2, SHIELD: 1, CAP: 0, BOW: 0, ARROWS: 0, MAIL: 0, RING: 0})
        self.assertIsNone(self.step())

    def test_the_friends_choice_is_seen_by_the_host(self):
        host, friend = self.games
        host.calls.clear()
        self.menu(self.friend, True)
        friend.put_on(2, 3, MAIL)
        wish = self.step()
        self.assertEqual(struct.unpack('<BH7H', wish), (GEAR, 14, 2, SWORD, SHIELD, CAP, MAIL, NONE, NO_SLOT))
        self.assertIsNone(self.step(), 'asked once')
        self.assertEqual(self.asks(wish), 0)
        self.assertEqual(self.both(), [[SWORD, SHIELD, CAP, MAIL, NONE]] * 2)
        self.assertEqual(host.calls, [('changed', host.bodies[2]), ('bodies',)])
        self.menu(self.friend, False)
        friend.calls.clear()
        self.assertIsNone(self.step())
        self.assertEqual(friend.calls, [], 'nothing left to do')

    def test_a_weapon_that_empties_the_other_hand(self):
        friend = self.games[1]
        friend.put_on(2, 0, BOW)
        self.assertEqual(self.asks(self.step()), 0)
        self.assertEqual(self.both(), [[BOW, NONE, CAP, NONE, NONE]] * 2)
        for slot, item in ((0, SWORD), (1, SHIELD)):
            friend.put_on(2, slot, item)
        self.step()
        friend.put_on(2, 0, NONE)
        self.assertEqual(self.asks(self.step()), 0)
        self.assertEqual(self.both(), [[FISTS, SHIELD, CAP, NONE, NONE]] * 2)

    def test_what_the_host_cannot_allow_goes_back(self):
        host, friend = self.games
        host.licences = {SWORD, SHIELD, CAP}
        friend.put_on(2, 3, MAIL)
        self.assertEqual(self.asks(self.step()), 0b10)
        self.assertIsNone(self.step())
        self.assertEqual(self.both(), [list(DRESSED)] * 2)
        self.assertEqual((friend.spare(MAIL), host.spare(MAIL)), (1, 1))

    def test_nobody_changes_clothes_behind_an_open_menu(self):
        host, friend = self.games
        for w, busy in ((self.friend, lambda on: self.menu(self.friend, on)),
                        (self.friend, lambda on: self.friend.image.put_global(TASK, struct.pack('<Q', 64 * on))),
                        (self.friend, lambda on: self.dll.ILCT_MirrorStill(on))):
            item = MAIL if host.wears(2)[3] == NONE else NONE
            busy(True)
            before = friend.wears(2)
            host.put_on(2, 3, item)
            self.assertIsNone(self.step())
            self.assertEqual(friend.wears(2), before)
            busy(False)
            self.assertIsNone(self.step())
            self.assertEqual(friend.wears(2)[3], item)
        self.menu(self.host, True)
        friend.put_on(2, 2, NONE)
        wish = self.step()
        self.assertEqual(self.asks(wish), 0)
        self.assertEqual(host.wears(2)[2], CAP)
        self.menu(self.host, False)
        self.dll.ILCT_GearGrant(self.host.image.base, ctypes.byref(host.fns))
        self.assertEqual(host.wears(2)[2], NONE)

    def test_another_world_is_not_a_choice_of_the_player(self):
        self.dll.ILCT_GearSkip()
        self.games[1].wears(2, FISTS, NONE, NONE, NONE, NONE)
        self.assertIsNone(self.step())
        self.assertEqual(self.both(), [list(DRESSED)] * 2, 'the host\'s word counts')

    def test_the_second_accessory(self):
        host, friend = self.games
        for g in self.games:
            g.has_second(0, 2, 3)
            g.owned[RING] = 2
        host.seconds(2, RING)
        friend.seconds(2, MAIL)   # the friend's own save
        self.kept = 0
        self.assertIsNone(self.step())
        self.assertEqual(friend.seconds(2), MAIL, 'nothing changes before the copy is there')
        friend.put_on(2, 2, NONE)
        wish = self.step()
        self.assertEqual(struct.unpack('<7H', wish[3:])[-1], NO_SLOT)
        self.kept = 1
        self.assertIsNone(self.step())
        self.assertEqual((host.seconds(2), friend.seconds(2)), (RING, RING))
        self.assertEqual(self.asks(wish), 0)
        self.assertIsNone(self.step())
        self.assertEqual((host.seconds(2), host.wears(2)[2]), (RING, NONE), 'their own accessory never reaches the host')
        friend.put_on_second(1, 5, NONE, 1)
        self.assertEqual(self.asks(self.step()), 0)
        self.assertEqual((host.seconds(2), friend.seconds(2)), (NONE, NONE))
        friend.owned[SWORD] = 9   # more than the host has
        friend.put_on_second(1, 5, SWORD, 1)
        host.count(SWORD, 1)
        self.assertEqual(self.asks(self.step()), 0b10)
        self.assertIsNone(self.step())
        self.assertEqual((host.seconds(2), friend.seconds(2)), (NONE, NONE))

    def test_a_game_without_a_second_accessory(self):
        host, friend = self.games
        host.has_second(0, 2, 3)
        host.owned[RING] = 1
        host.seconds(2, RING)
        self.assertIsNone(self.step())
        friend.put_on(2, 3, MAIL)
        self.assertEqual(self.asks(self.step()), 0)
        self.assertIsNone(self.step())
        self.assertEqual((host.seconds(2), self.both()), (RING, [[SWORD, SHIELD, CAP, MAIL, NONE]] * 2))

    def test_damaged_records(self):
        whole = struct.pack('<BH7H', GEAR, 14, 2, *DRESSED, NONE)
        self.assertEqual(self.dll.ILCT_GearWish(0, 1, whole, 17), 1)
        for bad in (whole[:-1], *(struct.pack('<BH7H', GEAR, 14, who, *DRESSED, NONE) for who in (40, 0xFFFF))):
            self.assertEqual(self.dll.ILCT_GearWish(0, 1, bad, len(bad)), 0)


if __name__ == '__main__':
    unittest.main()
