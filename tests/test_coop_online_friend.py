"""A friend's own character: a seat in the host's party, walked by the friend, and never anywhere the host's game cannot walk to."""
from __future__ import annotations

import ctypes
import math
import shutil
import struct
import tempfile
import time
import unittest
from pathlib import Path

import net_api
import net_support
import test_coop_online as online
from coop_native_support import native_test
from coop_online_support import CODE, coop_dll, net_dll
from coop_online_world import World
from test_coop_online_walk import RUN, Host, Order, State, apart
from test_coop_online_world import ACT, REFUSED, SEAT, STEER, WISH, rec

F = ctypes.c_float


def steer(visit: int, ms: int, at, heading: float = 0, speed: float = 0) -> bytes:
    return rec(STEER, 'BI6f', visit, ms, *at, heading, heading, speed)


@native_test
class RuleTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))

    def test_the_seat_a_friend_gets(self):
        for name, taken, with_pad, in_use, want in (('nobody else', 0, 0, 0, 1), ('a second pad', 0, 0b0010, 0b0010, 2), ('a friend before', 0b0010, 0, 0, 2),
                                                    ('pads that are off', 0, 0b1110, 0b0010, 2), ('an unused seat before a pad that is off', 0, 0b0110, 0, 3),
                                                    ('all pads on', 0, 0b1110, 0b1110, 0), ('three friends', 0b1110, 0, 0, 0)):
            with self.subTest(name):
                self.assertEqual(self.dll.ILCT_FreeSeat(taken, with_pad, in_use), want)

    def follow(self, state, at, here, heading=0.0, speed=0.0) -> Order:
        out = Order()
        self.dll.ILCT_Follow(ctypes.byref(state), ctypes.byref(Host(0, (F * 3)(*at), heading, heading, speed)), (F * 3)(*here), ctypes.byref(out))
        return out

    def test_the_host_never_lets_it_jump_or_race(self):
        for name, at, here, heading, speed, most in (('at once far away', (50, 0, 0), (0, 0, 0), 0, 0, 0.161), ('faster than anybody', (1, 0, 0), (0, 0, 0), 0, 9, 0.161),
                                                     ('runs beside', (0, 0, 0.5), (0, 0, 0), 0, RUN, 0.161), ('another floor', (0, 40, 0), (0, 0, 0), 0, RUN, 0)):
            with self.subTest(name):
                go = self.follow(State(), at, here, heading, speed)
                self.assertFalse(go.jump)
                self.assertLessEqual(go.speed, most)
                self.assertTrue(most == 0 or go.speed > 0)
        self.assertAlmostEqual(self.follow(State(), (50, 0, 0), (0, 0, 0)).heading, math.pi / 2, 5)

    def test_when_the_friend_is_put_back(self):
        """The host's place comes late, stops at a wall for a while, or stays there."""
        self.dll.ILCT_Astray.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint64]
        for name, late, stuck, want in (('at home', 5, None, 0), ('a poor line', 60, None, 0), ('behind a wall', 6, (120, 10 ** 9), 'again and again'), ('held for a moment', 6, (120, 150), 0)):
            with self.subTest(name):
                trail, places, back = ctypes.create_string_buffer(self.dll.ILCT_TrailSize()), [], []
                here, kept = [0.0, 0.0, 0.0], None
                for frame in range(900):
                    here[2] += RUN
                    places.append(list(here))
                    host = places[max(0, frame - late)]
                    if stuck and stuck[0] <= frame < stuck[1]:
                        kept = kept or host
                        host = kept
                    if self.dll.ILCT_Astray(trail, ctypes.byref(Host(0, (F * 3)(*host), 0, 0, 0)), (F * 3)(*here), 1000 + frame * 16):
                        back.append(frame)
                        here = list(host)
                if want == 0:
                    self.assertEqual(back, [])
                else:
                    self.assertGreater(back[0], 120 + 60, 'not at once')
                    self.assertLess(back[0], 120 + 320)
                    self.assertGreater(min(b - a for a, b in zip(back, back[1:])), 60)

    def test_in_the_friends_game(self):
        """The leader is walked by the player. Every other unit goes where the host's is."""
        host, friend = World(self.dll, foes=2), World(self.dll, foes=2, seed=2)
        self.addCleanup(host.image.close)
        self.addCleanup(friend.image.close)
        for name in ('ILCT_MirrorHear', 'ILCT_MirrorOwn'):
            getattr(self.dll, name).argtypes = [ctypes.c_uint64, ctypes.c_uint64, *[ctypes.c_void_p][:name == 'ILCT_MirrorOwn']]
        for name in ('ILCT_MirrorStep', 'ILCT_MirrorWay'):
            getattr(self.dll, name).argtypes = [ctypes.c_uint64, *[ctypes.c_void_p][:name == 'ILCT_MirrorStep']]
        self.dll.ILCT_MirrorClear()
        now, told, asked = 1000, [], (ctypes.c_uint32 * 2)()
        own, other = friend.names[2].actor, friend.names[1].actor

        def frames(n: int):
            nonlocal now
            for _ in range(n):
                now += 16
                self.assertTrue(self.dll.ILCT_MirrorHear(host.image.base, now))
                self.assertTrue(self.dll.ILCT_MirrorStep(friend.image.base, (ctypes.c_uint32 * 11)()))
                out = ctypes.create_string_buffer(1100)
                if n := self.dll.ILCT_MirrorOwn(friend.image.base, now, out):
                    told.append(out.raw[:n])
        frames(5)
        self.assertEqual((self.dll.ILCT_MirrorWay(own), told), (1, []), 'before a seat comes it is one of the host\'s units')
        self.dll.ILCT_MirrorSeat(1, 2, 0)
        self.dll.ILCT_PartyPeekRequest(0, ctypes.byref(asked), ctypes.byref(asked, 4))
        before = asked[0]
        frames(130)
        self.dll.ILCT_PartyPeekRequest(0, ctypes.byref(asked), ctypes.byref(asked, 4))
        self.assertEqual((asked[1], asked[0] - before), (2, 3), 'asks for its leader once a second')
        self.assertEqual(told, [])
        friend.game.leader(2)
        frames(1)
        self.assertEqual((self.dll.ILCT_MirrorWay(own), len(told)), (0, 1))
        self.assertNotEqual(self.dll.ILCT_MirrorWay(other), 0)
        friend.set(2, at=[2.0, 1.0, 5.0], turn=[RUN, 0.5, 0.5])
        told.clear()
        frames(60)
        self.assertIn(len(told), range(18, 32), 'thirty a second while it runs')
        kind, _, visit, ms, *place = struct.unpack('<BHBI6f', told[-1])
        self.assertEqual((kind, ms), (STEER, now if len(told) and ms == now else ms))
        self.assertEqual([round(v, 4) for v in place], [2, 1, 5, 0.5, 0.5, 0.1])
        friend.set(2, turn=[0, 0.5, 0.5])
        frames(2)
        told.clear()
        frames(60)
        self.assertIn(len(told), range(3, 6), 'four a second while it stands')
        host.set(2, at=[60.0, 1.0, 5.0])
        ways = []
        for _ in range(140):
            frames(1)
            ways.append(self.dll.ILCT_MirrorWay(own))
        self.assertEqual(sorted(set(ways)), [0, 3], 'put back, never walked')
        self.assertGreater(ways.index(3), 50)


    def test_the_hosts_world_stops_while_units_are_on_their_way(self):
        host, friend = World(self.dll, foes=2), World(self.dll, foes=2, seed=2)
        self.addCleanup(host.image.close)
        self.addCleanup(friend.image.close)
        self.addCleanup(self.dll.ILCT_MirrorStands, 0, 0)
        self.dll.ILCT_MirrorHear.argtypes = [ctypes.c_uint64] * 2
        self.dll.ILCT_MirrorStep.argtypes = [ctypes.c_uint64, ctypes.c_void_p]
        self.dll.ILCT_MirrorWay.argtypes = [ctypes.c_uint64]
        self.dll.ILCT_MirrorClear()
        self.dll.ILCT_MirrorStands(0, 0)
        foe = 10
        now = 1000

        def frames(n: int):
            nonlocal now
            for _ in range(n):
                now += 16
                self.assertTrue(self.dll.ILCT_MirrorHear(host.image.base, now))
                self.assertTrue(self.dll.ILCT_MirrorStep(friend.image.base, (ctypes.c_uint32 * 11)()))
        at = [20.0, 1.0, 9.0]
        host.set(foe, at=at, turn=[RUN, 0, 0])
        friend.set(foe, at=at)
        frames(10)
        host.set(foe, at=[20.0, 1.0, 11.5])
        actor = friend.names[foe].actor
        place = lambda: [round(v, 3) for v in struct.unpack('<3f', ctypes.string_at(actor + 0xD0, 12))]
        host.set(foe, turn=[0, 0, 0])
        ways = []
        for _ in range(110):
            frames(1)
            ways.append(self.dll.ILCT_MirrorWay(actor))
        self.assertEqual((ways[:90].count(2), ways.count(2)), (0, 1), 'something is in its way here')
        self.dll.ILCT_MirrorStands(1, 0)
        frames(20)
        self.assertEqual((self.dll.ILCT_MirrorWay(actor), self.dll.ILCT_MirrorStands(1, 1)), (1, 0), 'first it may walk there')
        frames(20)
        self.assertEqual(place(), [20.0, 1.0, 11.5])
        puts = self.dll.ILCT_MirrorStands(1, 1)
        self.assertGreater(puts, 0)
        frames(60)
        self.assertEqual(self.dll.ILCT_MirrorStands(0, 0), 0, 'and stays')


@native_test
class HostTest(online.OnlineCase):
    def setUp(self):
        super().setUp()
        self.folder = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(self.folder.cleanup)

    def raw(self, name: str = 'Party One'):
        net = net_api.Net(shutil.copy(net_dll(), Path(self.folder.name) / f'{name}-{time.time_ns()}.dll'))
        net_api.stay_on_this_pc(net, self.port, [])
        self.addCleanup(lambda: net.close())
        self.assertEqual(net.connect(1, CODE.encode(), name.encode(), online.OnlineSessionTest.build_id().encode(), b'127.0.0.1'), 0)
        return net

    def hear(self, net, into: dict) -> dict:
        for e in net.events():
            if e['kind'] == 'MESSAGE' and e['stream'] == 0:
                data, at = e['data'], 0
                while at < len(data):
                    kind, n = struct.unpack_from('<BH', data, at)
                    if kind == SEAT:
                        into['seat'] = struct.unpack_from('<BH', data, at + 3)
                    elif kind == 1:
                        into['visit'] = data[at + 7]
                    elif kind == REFUSED:
                        into['refused'] = into.get('refused', 0) + 1
                    at += 3 + n
            elif e['kind'] == 'STATE':
                into['state'] = e['state']
        return into

    def until(self, host, nets, ready, timeout: float = 8):
        end = time.time() + timeout
        while not ready():
            self.assertLess(time.time(), end, [i for _, i in nets])
            if (s := host.status())['asks']:
                host.do('command', 'ANSWER', peer=s['asks'], accept=1)
            for net, into in nets:
                self.hear(net, into)
            time.sleep(0.004)

    def playing(self, *with_pad: int):
        host = self.open()
        host.do('world', foes=2)
        host.do('play', *with_pad)
        return host

    def test_a_friend_walks_in_the_hosts_party(self):
        host, told = self.playing(), {}
        net = self.raw()
        self.until(host, [(net, told)], lambda: told.get('seat', (0, 0))[1] != 0xFFFF and 'visit' in told)
        self.assertEqual(told['seat'], (1, 2), 'the first seat, and the first character after the leader')
        self.assertTrue(host.do('seat', 1)['remote'])
        began, at, turn, off = time.perf_counter(), list(host.do('seat', 1)['at']), 0.0, []
        last = began
        for step in range(260):
            now = time.perf_counter()
            turn += 0.6 if step % 40 == 39 else 0
            at = [at[0] + 6 * (now - last) * math.sin(turn), at[1], at[2] + 6 * (now - last) * math.cos(turn)]
            last = now
            message = steer(told['visit'], int((now - began) * 1000) + 1, at, turn, RUN)
            net.send(0, 1, message, len(message), 0)
            self.hear(net, told)
            off.append(apart(host.do('seat', 1)['at'], at))
            time.sleep(0.02)
        message = steer(told['visit'], int((now - began) * 1000) + 90, at, turn, 0)
        net.send(0, 1, message, len(message), 0)
        self.until(host, [(net, told)], lambda: apart(host.do('seat', 1)['at'], at) < 0.6, 3)
        off.sort()
        print(f'\nA friend runs: the host has them {off[len(off) // 2]:.2f} m off in the middle, {off[-1]:.2f} m at most')
        self.assertLess(off[len(off) * 9 // 10], 1.5)
        self.assertEqual(host.status()['peers'][0]['present'], 1)
        time.sleep(1)
        place = host.do('seat', 1)['at']
        self.assertLess(apart(place, at), 0.6)
        message = steer(told['visit'] + 1, 900000, [place[0] + 30, place[1], place[2]], 0, RUN)
        net.send(0, 1, message, len(message), 0)
        time.sleep(0.3)
        self.assertLess(apart(host.do('seat', 1)['at'], place), 0.05, 'a place in another area')
        host.do('world', 'visits')
        host.do('world', 'nothing_loads')
        host.do('world', 'screen', 2)
        host.do('call', 'ILCT_OnlineForceField', 0)
        far = [place[0] + 40, place[1], place[2]]
        for k in range(8):
            message = steer(told['visit'], 910000 + 50 * k, far, 0, 0)
            net.send(0, 1, message, len(message), 0)
            self.hear(net, told)
            time.sleep(0.05)
        self.assertIsNone(host.do('world', 'last_put'))
        host.do('world', 'screen')
        host.do('call', 'ILCT_OnlineForceField', 1)
        self.until(host, [(net, told)], lambda: host.do('world', 'last_put'), 2)
        _, at, *how = host.do('world', 'last_put')
        self.assertLess(apart(at, far), 0.01, 'where they walked to meanwhile')
        self.assertEqual(how, [0, 1])

    def test_a_place_the_host_cannot_walk_to(self):
        host, told = self.playing(), {}
        net = self.raw()
        self.until(host, [(net, told)], lambda: told.get('seat', (0, 0))[1] != 0xFFFF and 'visit' in told)
        x, y, z = host.do('seat', 1)['at']
        host.do('world', 'visits')
        host.do('world', 'nothing_loads')
        up, began = [x, y + 30, z], time.perf_counter()
        puts = []
        while time.perf_counter() - began < 1.5 and not puts:
            message = steer(told['visit'], int((time.perf_counter() - began) * 1000) + 1, up, 0, 0)
            net.send(0, 1, message, len(message), 0)
            self.hear(net, told)
            if put := host.do('world', 'last_put'):
                puts.append((time.perf_counter() - began, put[1]))
            time.sleep(0.03)
        self.assertEqual(len(puts), 1)
        self.assertGreater(puts[0][0], 0.5, 'not at once')
        self.assertLess(apart(puts[0][1], up), 0.01)
        self.assertEqual(host.status()['peers'][0]['present'], 1)

    def test_somebody_silent_stands_still(self):
        host, told = self.playing(), {}
        net = self.raw()
        self.until(host, [(net, told)], lambda: told.get('seat', (0, 0))[1] != 0xFFFF and 'visit' in told)
        at = host.do('seat', 1)['at']
        message = steer(told['visit'], 5, at, 0, RUN)
        net.send(0, 1, message, len(message), 0)
        end = time.time() + 2
        while time.time() < end:
            self.hear(net, told)
            time.sleep(0.01)
        self.assertLess(apart(host.do('seat', 1)['at'], at), 1.5, 'not on and on in the last direction')

    def test_a_wish_nobody_can_grant_comes_back(self):
        """The menus do not run in this process."""
        host, told = self.playing(), {}
        net = self.raw()
        self.until(host, [(net, told)], lambda: told.get('seat', (0, 0))[1] != 0xFFFF and 'visit' in told)
        for visit, least in ((told['visit'], 0.35), (told['visit'] + 1, 0)):
            message = rec(WISH, 'BBHIH', visit, 3, 0x96, 0x10400001, 0xFFFF)
            told.pop('refused', None)
            began = time.perf_counter()
            net.send(0, 0, message, len(message), 1)
            self.until(host, [(net, told)], lambda: 'refused' in told)
            self.assertGreater(time.perf_counter() - began, least)
            self.assertLess(time.perf_counter() - began, least + 0.4)
        self.assertEqual((told['refused'], host.status()['peers'][0]['present']), (1, 1))

    def test_a_press_in_front_of_something(self):
        host, told = self.playing(), {}
        net = self.raw()
        self.until(host, [(net, told)], lambda: told.get('seat', (0, 0))[1] != 0xFFFF and 'visit' in told)
        message = rec(WISH, 'BBHIH', told['visit'], 4, 0, 0, 0xFFFF)
        net.send(0, 0, message, len(message), 1)
        self.until(host, [(net, told)], lambda: host.do('call', 'ILCT_TakeUses') == 1 << told['seat'][0])
        self.assertEqual(host.do('call', 'ILCT_TakeUses'), 0, 'once')
        peer = host.status()['peers'][0]['peer']
        for rights, talking in ((3, 1 << told['seat'][0]), (1, 0), (3, 1 << told['seat'][0])):
            host.do('command', 'RIGHTS', peer=peer, rights=rights)
            self.until(host, [(net, told)], lambda: host.do('call', 'ILCT_TalkingSeats') == talking)

    def test_nobody_changes_a_character_somebody_else_plays(self):
        host, told = self.playing(), {}
        net = self.raw()
        self.until(host, [(net, told)], lambda: told.get('seat', (0, 0))[1] != 0xFFFF and 'visit' in told)
        peer, own = host.status()['peers'][0]['peer'], told['seat'][1]
        hosts, nobodys = (m for m in (0, 2, 3) if m != own)
        for rights, allowed in ((3, {own, nobodys}), (1, {own})):
            host.do('command', 'RIGHTS', peer=peer, rights=rights)
            self.until(host, [(net, told)], lambda: (host.do('call', 'ILCT_TalkingSeats') != 0) == (rights == 3))
            self.assertEqual({m for m in (own, nobodys, hosts) if host.do('call', 'ILCT_WhoDecides', peer, m) == told['seat'][0]}, allowed)

    def test_seats_pads_and_leaving(self):
        host, first, second, third = self.playing(1), {}, {}, {}
        nets = [(self.raw('Party One'), first)]
        self.until(host, nets, lambda: first.get('seat', (0, 0xFFFF))[1] != 0xFFFF)
        self.assertTrue(host.do('seat', 1)['in_session'])
        self.assertFalse(host.do('seat', 1)['remote'], 'Player 2 plays on the couch')
        nets.append((self.raw('Party Two'), second))
        self.until(host, nets, lambda: 'seat' in second)
        self.assertEqual((first['seat'], second['seat']), ((2, 3), (3, 0xFFFF)), 'three characters: the second one watches')
        nets.append((self.raw('Party Three'), third))
        self.until(host, nets, lambda: 'seat' in third)
        self.assertEqual(third['seat'], (1, 2), 'the pad of Player 2 is off, so a friend can have the seat')
        self.assertTrue(host.do('seat', 3)['benched'])
        nets.pop(0)[0].close()
        self.until(host, nets, lambda: second['seat'][1] != 0xFFFF)
        self.assertEqual(second['seat'], (3, 3), 'and plays as soon as one is free')
        self.assertFalse(host.do('seat', 2)['remote'])
        host.do('command', 'CLOSE')
        end = time.time() + 3
        while any(host.do('seat', s)['remote'] for s in (1, 2, 3)):
            self.assertLess(time.time(), end)
            time.sleep(0.01)
        self.assertEqual([host.do('seat', s)['in_session'] for s in (1, 2, 3)], [True, False, False], 'the couch is as it was')

    def test_a_friend_who_sends_anything_else_has_to_go(self):
        good = steer(1, 5, (0, 0, 0))
        for stream, reliable, data in ((0, 1, good), (1, 0, good + good), (1, 0, good[:-1]), (1, 0, rec(SEAT, 'BHB', 1, 1, 0)),
                                       (1, 0, rec(WISH, 'BBHIH', 1, 3, 1, 1, 1)), (0, 1, rec(WISH, 'BBHIH', 1, 9, 1, 1, 1)), (0, 1, rec(REFUSED, '')),
                                       (0, 1, rec(ACT, 'IIHBBH', 1, 2, 3, 1, 0, 0)), (2, 1, bytes(40))):
            with self.subTest(stream=stream, data=data[:8]):
                self.port = net_support.free_port()
                host, told = self.playing(), {}
                net = self.raw()
                self.until(host, [(net, told)], lambda: 'seat' in told)
                end = time.time() + 5
                while host.status()['peers']:
                    self.assertLess(time.time(), end)
                    net.send(0, stream, data, len(data), reliable)
                    self.hear(net, told)
                    time.sleep(0.01)
                self.assertEqual(host.status()['text'], 'Party One was removed: that game sent something wrong.')
                self.assertFalse(host.do('seat', 1)['remote'])


if __name__ == '__main__':
    unittest.main()
