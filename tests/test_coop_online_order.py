"""What a friend chooses in their own menus: it goes through the seat's menu in the host's game, with the same checks as a couch guest's."""
from __future__ import annotations

import ctypes
import struct
import unittest

import test_coop_frontend as fe
import test_coop_menu as tm
import test_coop_submit as ts
import test_coop_targets as tg
from coop_native_support import native_test
from coop_online_gear import CAP, FISTS, Gear, between_frames
from coop_online_world import World
from coop_online_support import coop_dll
from coop_session_support import FACT, GATE, PHASE, SEATF, GameWorld, Record
from test_coop_online_world import SEAT, STEER, WISH, rec

REFUSED, GEAR = 12, 16
PEER, OTHER, VISIT = 7, 8, 3
CHARACTER, GAMBITS, ORDER = 1, 2, 3
CURE, RAISE = 0x00, 0x04
NOBODY = 0xFFFF


def wish(kind: int, what: int, target: int = 0, reserve: int = NOBODY, visit: int = VISIT) -> bytes:
    return rec(WISH, 'BBHIH', visit, kind, what, target, reserve)


def told(raw: bytes) -> list[tuple]:
    out, at = [], 0
    while at < len(raw):
        peer, kind, n = struct.unpack_from('<BBH', raw, at)
        out.append((peer, kind, *(struct.unpack_from('<BHB', raw, at + 4) if kind == SEAT else ())))
        at += 4 + n
    return out


class HostTest(fe.LayerCase):
    """The host's menus, its orders and a small world. Player 2 is a friend with character 1, Player 3 a couch guest with character 2."""

    def setUp(self):
        super().setUp()
        self.gw = GameWorld(self.img)
        self.actors = self.gw.party([0, 1, 2])
        for member, a in enumerate(self.actors):
            record = self.gw.battle + 8 + member * 0x1C8
            self.img.p64(a.actor + 0x698, record)
            a.battle = record
            a.set_hp(100)
            a.set_status(0)
        self.foes = [self.gw.add_actor(10 + k, 9, handle_class=0x200000, position=(20.0 + k, 2.0, 30.0)) for k in range(2)]
        self.g = ts.Doubles(self.img)
        for member, a in enumerate(self.actors):
            self.g.gambits[member] = a.battle
        self.d.ILCT_SubSetImageBase(self.img.base)
        self.d.ILCT_SubSetFns(ctypes.byref(self.g.fns))
        self.d.ILCT_SubStart(self.img.base, self.now)
        self.d.ILCT_FriendWish.argtypes = [ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint64]
        self.d.ILCT_FriendsStep.argtypes = [ctypes.c_uint64, ctypes.c_uint64, ctypes.c_void_p]
        self.d.ILCT_FriendsClear()
        self.addCleanup(self.d.ILCT_FriendsClear)
        self.d.ILCT_FriendIn(PEER)
        self.told()
        self.flags[1] = fe.SEAT_FULL | SEATF['REMOTE']
        self.publish()
        self.pick()
        self.told()

    def tearDown(self):
        self.d.ILCT_SubStop()
        self.d.ILCT_SubSetFns(None)
        super().tearDown()

    def publish(self, **kw):
        super().publish(**kw)
        for s, a in enumerate(getattr(self, 'actors', [])):
            e = self.rec.seat[s]
            e.handle, e.actor, e.phys = self.handle(a), a.actor, a.phys
        self.d.ILCT_TownSessionPublish(ctypes.byref(self.rec))

    def handle(self, a) -> int:
        return (0x100000 if a in self.actors else 0x200000) | a.index

    def pick(self, foes=None, hp=100, reserve=()):
        actors = [tg.foe(self.handle(f), x=3.0 + k, actor=f.actor) for k, f in enumerate(self.foes if foes is None else foes)]
        self.p = tg.picker(actors=actors, party=[(self.handle(a), m, hp if m == 2 else 100, 0) for m, a in enumerate(self.actors)], reserve=reserve,
                           issuer_handle=self.handle(self.actors[1]))
        for k, a in enumerate(self.actors):
            self.p.party[k].actor = a.actor
        self.d.ILCT_FeSetPicker(1, ctypes.byref(self.p), 0)

    def told(self) -> list[tuple]:
        out = ctypes.create_string_buffer(1100)
        n = self.d.ILCT_FriendsStep(self.img.base, self.now, out)
        return told(out.raw[:n])

    def wishes(self, bytes_: bytes, beats: int = 1, peer: int = PEER) -> list:
        """The calls into the game that come of it."""
        self.g.calls.clear()
        self.assertEqual(self.d.ILCT_FriendWish(peer, bytes_, len(bytes_), VISIT, self.now), 1)
        for _ in range(beats):
            self.beat()
            self.d.ILCT_GtqDrain()
            self.d.ILCT_SubStep(self.now)
        return [c for c in self.g.calls if c[0] in ('submit', 'reserve', 'dismiss', 'set')]

    def test_an_attack_reaches_the_foe_the_friend_named(self):
        for foe in self.foes:
            with self.subTest(hex(self.handle(foe))):
                self.assertEqual(self.wishes(wish(ORDER, fe.ATTACK, self.handle(foe))),
                                 [('submit', self.handle(self.actors[1]), self.handle(foe), fe.ATTACK, 0)])
                self.assertEqual(self.told(), [])
        self.assertEqual(self.wishes(wish(ORDER, fe.ATTACK, self.handle(self.foes[0])), beats=3), [
            ('submit', self.handle(self.actors[1]), self.handle(self.foes[0]), fe.ATTACK, 0)], 'once')

    def test_a_learned_magick_on_a_friend_oneself_and_the_reserve(self):
        self.d.ILCT_FeSetShared(ctypes.byref(tm.shared(magicks=(0, 1, 3))), 0)
        self.d.ILCT_FeSetSeatState(1, ctypes.byref(tm.seat(member=1, summary=(6, 7, 8, 9))), 0)
        self.beat(dt=300)
        self.pick(reserve=(4, 5))
        me = self.handle(self.actors[1])
        for target in (self.actors[0], self.actors[1]):
            with self.subTest(self.handle(target)):
                self.assertEqual(self.wishes(wish(ORDER, CURE, self.handle(target))), [('submit', me, self.handle(target), CURE, 0)])
                self.assertIn(('available', 1, CURE), self.g.calls, 'the game is asked for the licence once more')
        self.assertEqual(self.wishes(wish(ORDER, CURE, 0, 5)), [('reserve', me, 0, 5, CURE, 0)])
        self.assertEqual(self.told(), [])

    def test_what_a_couch_guest_could_not_do_is_refused_and_heard_there(self):
        foe = self.handle(self.foes[0])
        for name, asked in (('nobody has that number', wish(ORDER, fe.ATTACK, 0x200077)), ('an action not in the menu', wish(ORDER, 0x200, foe)),
                            ('a magick nobody learned', wish(ORDER, CURE, self.handle(self.actors[1]))), ('a monster\'s action', wish(ORDER, 0x150, foe)),
                            ('a number above all actions', wish(ORDER, 0xFFFF, foe)), ('to dismiss what somebody else called', wish(ORDER, 0x113, self.handle(self.actors[1]))),
                            ('the place is another one', wish(ORDER, fe.ATTACK, foe, visit=VISIT + 1)), ('a reserve that is not there', wish(ORDER, fe.ATTACK, 0, 5))):
            with self.subTest(name):
                self.assertEqual(self.wishes(asked), [])
                self.assertEqual(self.told(), [(PEER, REFUSED)])
                self.assertEqual([c for c in self.g.calls if c[0] == 'sound'], [], 'not in the host\'s ears')

    def test_the_game_says_no(self):
        self.g.admission_code = 0x13
        self.assertEqual(self.wishes(wish(ORDER, fe.ATTACK, self.handle(self.foes[0]))), [])
        self.assertEqual(self.told(), [(PEER, REFUSED)])
        self.g.admission_code = 0
        self.pick(foes=[])
        self.wishes(wish(ORDER, fe.ATTACK, self.handle(self.foes[0])))
        self.assertEqual(self.told(), [(PEER, REFUSED)], 'gone meanwhile')

    def test_a_menu_that_stays_shut_refuses_after_a_while(self):
        self.publish(gates=0)
        self.assertEqual(self.wishes(wish(ORDER, fe.ATTACK, self.handle(self.foes[0])), beats=5), [])
        self.assertEqual(self.told(), [], 'the menus may come back')
        self.beat(dt=400)
        self.assertEqual(self.told(), [(PEER, REFUSED)])
        self.publish()
        self.assertEqual(self.wishes(wish(GAMBITS, 1), beats=2), [], 'and the old order is not run any more')

    def test_only_the_own_seat_and_only_while_there(self):
        order = wish(ORDER, fe.ATTACK, self.handle(self.foes[0]))
        self.assertEqual(self.wishes(order, peer=OTHER), [], 'somebody without a seat')
        self.d.ILCT_FriendAway(PEER)
        self.assertEqual(self.wishes(order), [])
        self.assertEqual(self.told(), [])

    def test_a_free_character_can_be_taken_and_no_other(self):
        self.assertEqual(self.wishes(wish(CHARACTER, 2)), [])
        self.assertEqual(self.told(), [(PEER, REFUSED)], 'the couch guest plays it')
        before = self.requested(1)[0]
        self.wishes(wish(CHARACTER, 0))
        self.assertEqual((self.told(), self.requested(1)[0]), ([(PEER, REFUSED)], before), 'the host plays it')
        self.wishes(wish(CHARACTER, 3))
        self.assertEqual((self.told(), self.requested(1)), ([], (before + 1, 3)))
        self.members[1] = 3
        self.publish()
        self.assertEqual(self.told(), [(PEER, SEAT, 1, 3, 0)])

    def test_gambits_as_the_friend_wants_them(self):
        self.d.ILCT_FeSetSeatState(1, ctypes.byref(tm.seat(member=1, gambits=False)), 0)
        self.assertEqual(self.wishes(wish(GAMBITS, 0)), [], 'they are off')
        self.assertEqual(self.wishes(wish(GAMBITS, 1)), [('set', 1, 1)])
        self.assertEqual(self.told(), [(PEER, SEAT, 1, 1, 1)])

    def test_whose_gear_a_friend_may_change(self):
        between_frames(self.img, self.gw.battle)
        gear = Gear(self.img, self.gw.battle, {}, {CAP: 3})
        for m in range(4):
            gear.wears(m, FISTS, *[NOBODY] * 4)
        self.d.ILCT_GearClear()
        self.addCleanup(self.d.ILCT_GearClear)
        self.d.ILCT_GearGrant.argtypes = [ctypes.c_uint64, ctypes.c_void_p]
        for member, right, peer, want in ((1, 0, PEER, CAP), (0, 0, PEER, NOBODY), (0, 0, OTHER, NOBODY), (0, 1, PEER, NOBODY), (3, 1, PEER, CAP)):
            with self.subTest(member=member, right=right, peer=peer):
                self.d.ILCT_FriendMay(PEER, right)
                bytes_ = rec(GEAR, '7H', member, FISTS, NOBODY, CAP, NOBODY, NOBODY, NOBODY)
                self.assertEqual(self.d.ILCT_GearWish(peer, 0, bytes_, len(bytes_)), 1)
                self.d.ILCT_GearGrant(self.img.base, ctypes.byref(gear.fns))
                gear.loaded()
                self.assertEqual(gear.wears(member)[2], want)
                self.assertEqual(self.told(), [(PEER, REFUSED)] if want == NOBODY and peer == PEER else [])

    def test_the_time_on_the_line_is_given_back_once(self):
        foe, actor = self.handle(self.foes[0]), self.actors[1].actor
        self.d.ILCT_FriendLate(80)
        self.addCleanup(self.d.ILCT_FriendLate, 0)

        def does(action, phase, charged):
            self.img.p16(actor + 0x714, action)
            self.img.p32(actor + 0x710, foe)
            self.img.p8(actor + 0x6B4, phase)
            self.img.p32(actor + 0x768, charged)
            self.img.p32(actor + 0x76C, 3000)
            self.now += 16
            self.told()
            return ctypes.c_int32.from_address(actor + 0x768).value
        for name, before, most in (('from rest', (0x4021, 0), True), ('the gauge it is in', (fe.ATTACK, 4), False), ('the next one', (fe.ATTACK, 10), True)):
            with self.subTest(name):
                order = wish(ORDER, fe.ATTACK, foe)
                does(*before, 400)
                self.d.ILCT_FriendWish(PEER, order, len(order), VISIT, self.now)
                does(*before, 500)
                self.assertEqual(does(fe.ATTACK, 4, 600), 600)
                got = does(fe.ATTACK, 4, 700)
                self.assertIn(got, range(1700, 2000) if most else (700,))
                self.assertEqual([does(fe.ATTACK, 4, 800 + 100 * k) for k in range(20)], [800 + 100 * k for k in range(20)])

    def test_the_last_order_counts(self):
        a, b = (self.handle(f) for f in self.foes)
        order = wish(ORDER, fe.ATTACK, a)
        self.d.ILCT_FriendWish(PEER, order, len(order), VISIT, self.now)
        self.assertEqual([c[2] for c in self.wishes(wish(ORDER, fe.ATTACK, b))], [b])


@native_test
class FriendTest(unittest.TestCase):
    """The friend's game: a World whose leader is the character the host gave."""

    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))
        for name in ('ILCT_MirrorHear', 'ILCT_MirrorOwn'):
            getattr(self.dll, name).argtypes = [ctypes.c_uint64, ctypes.c_uint64, *[ctypes.c_void_p][:name == 'ILCT_MirrorOwn']]
        self.dll.ILCT_MirrorStep.argtypes = [ctypes.c_uint64, ctypes.c_void_p]
        self.dll.ILCT_MirrorOrder.argtypes = [ctypes.c_uint64, *[ctypes.c_uint32] * 4, ctypes.c_void_p]
        self.host, self.friend = World(self.dll, foes=2), World(self.dll, foes=2, seed=3)
        for i in (10, 11):
            self.friend.add(i, foe=100, generation=5)
        self.addCleanup(self.host.image.close)
        self.addCleanup(self.friend.image.close)
        self.dll.ILCT_MirrorClear()
        self.addCleanup(self.dll.ILCT_MirrorClear)
        self.now, self.sounds = 5000, self.dll.ILCT_MirrorSounds()
        self.dll.ILCT_MirrorSeat(1, 2, 0)
        self.friend.game.leader(2)
        self.standing(self.friend)
        self.frames(3)

    def frames(self, n: int = 1) -> list[tuple]:
        out, told_ = ctypes.create_string_buffer(3300), []
        for _ in range(n):
            self.now += 16
            self.assertTrue(self.dll.ILCT_MirrorHear(self.host.image.base, self.now))
            self.assertTrue(self.dll.ILCT_MirrorStep(self.friend.image.base, (ctypes.c_uint32 * 11)()))
            size, at = self.dll.ILCT_MirrorOwn(self.friend.image.base, self.now, out), 0
            while at < size:
                kind, k = struct.unpack_from('<BH', out.raw, at)
                if kind != STEER:
                    told_.append((kind, *struct.unpack_from('<BBHIH', out.raw, at + 3)))
                at += 3 + k
        return told_

    def number(self, world, key) -> int:
        return struct.unpack('<I', ctypes.string_at(world.names[key].actor + 8, 4))[0]

    def asked(self) -> tuple[int, int]:
        out = (ctypes.c_uint32 * 2)()
        self.dll.ILCT_PartyPeekRequest(0, out, ctypes.byref(out, 4))
        return tuple(out)

    def refused(self) -> int:
        n = self.dll.ILCT_MirrorSounds() - self.sounds
        self.sounds += n
        return n

    def test_an_order_names_the_hosts_units(self):
        out = ctypes.create_string_buffer(64)
        me, foe = self.number(self.friend, 2), self.number(self.friend, 11)
        self.assertNotEqual(foe, self.number(self.host, 11), 'instrument: the two games have other numbers')

        def order(source, target, reserve=0, action=0x96):
            n = self.dll.ILCT_MirrorOrder(self.friend.image.base, source, target, reserve, action, out)
            return struct.unpack('<BHBBHIH', out.raw[:n])[2:] if n else None
        visit = order(me, foe)[0]
        self.assertEqual(order(me, foe), (visit, ORDER, 0x96, self.number(self.host, 11), NOBODY))
        self.assertEqual(order(me, me, action=0x54), (visit, ORDER, 0x54, self.number(self.host, 2), NOBODY))
        self.assertEqual(order(me, 0, 5, 0x04), (visit, ORDER, 0x04, 0, 5), 'somebody in reserve')
        self.assertIsNone(order(self.number(self.friend, 1), foe), 'another character')
        self.assertIsNone(order(foe, me), 'a foe')
        self.assertIsNone(order(me, 0x00200099), 'nobody the host knows')
        self.friend.game.leader(3)
        self.assertIsNone(order(me, foe), 'not the leader here')

    def test_what_stands_in_front_of_them_is_for_the_host_to_find(self):
        out = ctypes.create_string_buffer(64)
        use = lambda: (n := self.dll.ILCT_MirrorUse(self.friend.image.base, out)) and out.raw[3:n]
        self.dll.ILCT_MirrorUse.argtypes = [ctypes.c_uint64, ctypes.c_void_p]
        self.assertEqual(struct.unpack('<BBHIH', use())[1:], (4, 0, 0, NOBODY))
        self.friend.game.leader(3)
        self.assertEqual(use(), 0, 'not their character')

    def party(self, expect: int) -> tuple[list, int]:
        out = (ctypes.c_int32 * 10)()
        self.now += 16
        self.assertTrue(self.dll.ILCT_MirrorHear(self.host.image.base, self.now))
        self.assertEqual(self.dll.ILCT_MirrorRoster(self.friend.image.base, self.now, out), expect)
        return list(out[:9]), out[9]

    def test_the_party_follows_the_hosts(self):
        put = lambda at, form, v: self.friend.image.put_global(at, struct.pack(form, v))
        AREA, LOCKS, MENU, TASK = 0x1EED064, 0x22CB720, 0x2092734, 0x2EBF400
        self.dll.ILCT_MirrorRoster.argtypes = [ctypes.c_uint64, ctypes.c_uint64, ctypes.c_void_p]
        self.dll.ILCT_MirrorBodies.restype = ctypes.c_uint64
        put(AREA, '<i', -1)
        self.party(0)
        self.host.lead(0, 0, 5, 3)
        self.host.roster([0, 5, 3], [2, 4])
        self.now += 1000
        for at, form, busy, free in ((AREA, '<i', 0, -1), (LOCKS, '<I', 1 << 12, 0), (LOCKS, '<I', 1 << 19, 0), (MENU, '<I', 1, 0), (TASK, '<Q', 64, 0)):
            put(at, form, busy)
            self.party(0)
            put(at, form, free)
        mode = self.friend.game.battle + 0x5B04
        self.friend.image.p32(mode, 1)
        self.party(0)
        self.friend.image.p32(mode, 0)
        self.dll.ILCT_MirrorStill(6)
        self.party(0)
        self.dll.ILCT_MirrorStill(0)
        self.assertEqual(self.party(2), ([0, 5, 3, 255, 2, 4, 255, 255, 255], 1), 'the task found no room: at once')
        self.party(0)
        self.now += 1000
        self.party(2)
        self.friend.roster([0, 5, 3], [2, 4])
        self.now += 1000
        self.party(0)
        self.assertEqual(self.dll.ILCT_MirrorBodies(), 1 << 0 | 1 << 5 | 1 << 3)
        self.host.image.put(self.host.game.battle + 0x5A48, struct.pack('<9H', 0, 0xFFFF, 5, 3, 0xFFFF, 2, 4, 0xFFFF, 0xFFFF))
        self.now += 1000
        self.party(0)
        self.host.roster([2, 5, 3], [0, 4])
        self.now += 1000
        self.assertEqual(sum(self.dll.ILCT_MirrorRoster(self.friend.image.base, self.now + 1000 * k, (ctypes.c_int32 * 10)()) for k in range(9)), 0, 'not told yet')
        self.party(2)
        self.assertEqual(sum(self.dll.ILCT_MirrorRoster(self.friend.image.base, self.now + 1000 * k, (ctypes.c_int32 * 10)()) for k in range(1, 9)), 8,
                         'a party the game refuses is not asked for for ever')

    def standing(self, world, **members):
        for m in range(6):
            at = world.game.battle + 8 + m * 0x1C8
            hp = members.get(f'm{m}', 100)
            world.image.p32(at + 0x48, hp)
            for off in (0x3C, 0x64):
                world.image.p32(at + off, 0)

    def test_the_party_a_friend_chose_goes_to_the_host(self):
        put = lambda at, form, v, w=None: (w or self.friend).image.put_global(at, struct.pack(form, v))
        AREA, MENU, LOCKS, TASK = 0x1EED064, 0x2092734, 0x22CB720, 0x2EBF400
        self.dll.ILCT_MirrorRoster.argtypes = [ctypes.c_uint64, ctypes.c_uint64, ctypes.c_void_p]
        self.dll.ILCT_HostParty.argtypes = [ctypes.c_uint64, ctypes.c_uint64, ctypes.c_int32, ctypes.c_void_p]
        for w in (self.host, self.friend):
            put(AREA, '<i', -1, w)
            for at, form in ((MENU, '<I'), (LOCKS, '<I'), (TASK, '<Q')):
                put(at, form, 0, w)
            w.roster([0, 2, 3], [4, 5])
            self.standing(w, m0=0, m2=0, m3=0)
        wished = (ctypes.c_uint16 * 9)()
        wishes = lambda: (self.dll.ILCT_PartyWish(wished), list(wished))
        out = (ctypes.c_int32 * 10)()
        host = lambda take, late=0: self.dll.ILCT_HostParty(self.host.image.base, self.now + late, take, out)
        self.now += 1000
        self.party(0)
        self.friend.roster([4, 2, 3], [0, 5])
        self.now += 1000
        self.party(2)
        self.assertEqual(wishes()[0], 0, 'not the player: no menu was open')
        self.friend.roster([0, 2, 3], [4, 5])
        self.party(0)
        put(MENU, '<I', 1)
        self.party(0)
        self.friend.roster([4, 5, 3], [0, 2])
        self.party(0)
        self.assertEqual(wishes()[0], 0, 'the menu is still open')
        put(MENU, '<I', 0)
        self.party(0)
        self.assertEqual(wishes(), (1, [4, 5, 3, NOBODY, 0, 2, NOBODY, NOBODY, NOBODY]))
        for _ in range(100):
            self.party(0)
        self.assertEqual(wishes()[0], 0, 'asked once, and not undone here')
        put(MENU, '<I', 1, self.host)
        self.assertEqual(host(1), 0, 'the host is in a menu')
        put(MENU, '<I', 0, self.host)
        self.assertGreater(host(0, 5000), 0)
        self.assertEqual(list(out[:9]), [4, 5, 3, 255, 0, 2, 255, 255, 255])
        self.assertEqual(host(0, 5016), 0)
        put(MENU, '<I', 1, self.host)
        self.assertEqual(host(1), 0)
        self.host.roster([5, 2, 3], [0, 4])
        put(MENU, '<I', 0, self.host)
        self.assertEqual(host(0), 0, 'the host chose another one meanwhile')
        self.host.roster([0, 2, 3], [4, 5])
        self.standing(self.host, m4=0, m5=0, m3=0)
        self.assertEqual(host(1), 0, 'nobody of them stands')
        self.now += 17000
        self.party(2)

    def test_their_character_is_down(self):
        self.standing(self.friend, m2=0)
        self.friend.game.leader(3)
        self.assertEqual([w[2:4] for w in self.frames(3)], [(CHARACTER, 3)])
        seq = self.asked()[0]
        self.assertEqual([w[2:4] for w in self.frames(80)], [(CHARACTER, 3)], 'asks again and does not go back to the fallen one')
        self.dll.ILCT_MirrorRefuse()
        self.assertEqual(self.frames(100), [], 'refused: gives it time')
        self.assertEqual((self.asked()[0], self.refused()), (seq, 0))

    def test_another_character(self):
        self.assertEqual(self.frames(4), [])
        self.friend.game.leader(3)
        seq, _ = self.asked()
        self.assertEqual([w[2:4] for w in self.frames(50)], [(CHARACTER, 3)], 'asks the host once')
        self.assertEqual(self.asked()[0], seq, 'and leaves the leader for a second')
        self.dll.ILCT_MirrorSeat(1, 3, 0)
        self.assertEqual(self.frames(80), [])
        self.assertEqual(self.asked()[0], seq, 'the host agreed')
        self.friend.game.leader(2)
        self.assertEqual([w[2:4] for w in self.frames()], [(CHARACTER, 2)])
        self.dll.ILCT_MirrorRefuse()
        self.assertEqual(self.frames(), [])
        self.assertEqual((self.asked(), self.refused()), ((seq + 1, 3), 1), 'refused: back at once, and it is heard')

    def test_the_host_gives_another_one(self):
        seq, _ = self.asked()
        self.dll.ILCT_MirrorSeat(1, 3, 0)
        self.assertEqual(self.frames(), [], 'not a wish of the player')
        self.assertEqual(self.asked(), (seq + 1, 3))

    def gambits(self, on=None) -> int:
        battle = struct.unpack('<Q', ctypes.string_at(self.friend.image.base + 0x2EBF190 - 0x120000, 8))[0]
        at = battle + 8 + 2 * 0x1C8
        now = ctypes.string_at(at, 1)[0]
        if on is not None:
            ctypes.memmove(at, bytes([now & ~4 | on << 2]), 1)
        return now >> 2 & 1

    def test_gambits(self):
        self.gambits(1)
        self.assertEqual([w[2:4] for w in self.frames(5)], [(GAMBITS, 1)])
        self.dll.ILCT_MirrorSeat(1, 2, 1)
        self.assertEqual((self.frames(5), self.gambits()), ([], 1))
        self.dll.ILCT_MirrorSeat(1, 2, 0)
        self.assertEqual((self.frames(5), self.gambits()), ([], 0), 'the host\'s game switched them')
        self.gambits(1)
        self.assertEqual([w[2:4] for w in self.frames()], [(GAMBITS, 1)])
        self.dll.ILCT_MirrorRefuse()
        self.assertEqual((self.frames(5), self.gambits(), self.refused()), ([], 0, 1))


if __name__ == '__main__':
    unittest.main()
