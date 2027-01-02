"""What the host's world looks like on a friend's side: the records, the table, and two games talking."""
from __future__ import annotations

import ctypes
import random
import shutil
import struct
import tempfile
import time
import unittest
from pathlib import Path

import net_api
import net_support
from coop_native_support import native_test
from coop_online_support import CODE, coop_dll, net_dll
import test_coop_online as online

AREA, UNIT_IN, UNIT_OUT, MOVE, UNIT, PARTY, CHECK, ACT, SEAT, STEER, WISH, REFUSED, HIT = range(1, 14)
MARKS = 30
DOORS, TRAPS, FILM = 21, 22, 23
LICENCES, SHEET, LOOK, MUSIC = range(25, 29)


def rec(kind: int, form: str, *values) -> bytes:
    body = struct.pack('<' + form, *values)
    return struct.pack('<BH', kind, len(body)) + body


def move(count: int, visit: int = 1, ms: int = 5, at: float = 1.0) -> bytes:
    return rec(MOVE, 'BBI' + 'I6f' * count, visit, count, ms, *[v for i in range(count) for v in (i + 1, at, 2, 3, 0.5, 0.25, 1)])


def unit(number: int, timed: int = 0, *left: int) -> bytes:
    return rec(UNIT, 'III3h2B3I' + 'I' * len(left), number, 90, 100, -1, 40, 7, 12, 3, 0x08000201, timed, 5, *left)


GOOD = {
    'area': rec(AREA, 'I2B', 346, 1, 4),
    'unit in': rec(UNIT_IN, 'I3H2B3f', 0x30000A, 0xFFFF, 100, 2, 1, 7, 1.5, -2.5, 3),
    'unit out': rec(UNIT_OUT, 'I', 0x30000A),
    'nobody moves': move(0),
    'a full move': move(38),
    'unit': unit(7),
    'unit with two statuses': unit(7, 0x80000002, 3000, 4000),
    'unit with every status': unit(7, 0xFFFFFFFF, *range(32)),
    'party': rec(PARTY, '19H', *range(9), 0, *range(9)),
    'check': rec(CHECK, 'HI', 4, 0xDEADBEEF),
    'act': rec(ACT, 'IIHBBH', 0x10400001, 0x10400002, 0x21E, 2, 7, 0),
    'hit': rec(HIT, 'IIHHBiBiB', 0x10400002, 0x10400001, 0x96, 0xF07, 2, -1234, 0, 99, 7),
    'poison': rec(HIT, 'IIHHBiB', 0x10400002, 0, 0, 0xFFFF, 1, -9, 0),
    'a fall': rec(HIT, 'IIHHBiBiB', 0x10400002, 0, 0xFFFF, 0xFFFF, 2, 90, 0, 4, 0),
    'seat': rec(SEAT, 'BHB', 3, 5, 1),
    'steer': rec(STEER, 'BI6f', 4, 123456, 1.5, -2, 3, 0.5, 0.25, 0.1),
    'wish': rec(WISH, 'BBHIH', 4, 3, 0x96, 0x10400002, 0xFFFF),
    'refused': rec(REFUSED, ''),
    'marks': rec(MARKS, '3BI8BH2BIBH', 1, 1, 1, 0x10400002, 1, 9, 20, 2, 4, 255, 15, 7, 5, 4, 9, 0x10400001, 12, 300),
    'film': rec(FILM, 'BB', 32, 1),
    'licences': rec(LICENCES, 'H46s', 5, b'\x01' * 46),
    'gambits': rec(SHEET, 'HB26H', 5, 2, *[0x6001, 0x21] * 12, 0xFFF, 12),
    'look': rec(LOOK, 'I4H2I40s', 0x10400001, 9, 130, 130, 130, 0x80FF8080, 0x80808080, b'Pyro Wolf'),
    'music': rec(MUSIC, 'h', 74),
    'no music': rec(MUSIC, 'h', -1),
    'traps': rec(TRAPS, 'I', 0x80000005),
    'doors': rec(DOORS, 'HHBB HB2I HB HB HB4f HBI', 80, 250, 1, 5, 35, 0, 3, 1, 0x62, 0x33, 0x100, 2, 0x30B, 0x81, 0, 60, 1, 0, 0x405, 0, 1 << 31),
}


@native_test
class RecordTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))

    def read(self, data: bytes) -> tuple[int, bytes]:
        again, n = ctypes.create_string_buffer(2048), ctypes.c_uint32()
        # An exact copy at the end of its own buffer: a read past it would be another record's bytes.
        used = self.dll.ILCT_OnlineReadRecord(bytes(data), len(data), again, 2048, ctypes.byref(n))
        return used, again.raw[:n.value]

    def test_there_and_back(self):
        for name, data in GOOD.items():
            with self.subTest(name):
                self.assertEqual(self.read(data), (len(data), data))
                self.assertEqual(self.read(data + b'next'), (len(data), data))
                self.assertLessEqual(len(data), 1100)

    def test_damage_is_refused(self):
        for name, data in GOOD.items():
            for cut in range(len(data)):
                self.assertEqual(self.read(data[:cut])[0], 0, (name, cut))
            longer = data[:1] + struct.pack('<H', len(data) - 2) + data[3:] + b'x'
            self.assertEqual(self.read(longer)[0], 0, name)
        bad = {'no such action': rec(ACT, 'IIHBBH', 1, 2, 0x21F, 2, 0, 0), 'hit with no such action': rec(HIT, 'IIHHBiB', 2, 1, 0x21F, 0, 1, 1, 0),
               'a fall by somebody': rec(HIT, 'IIHHBiB', 2, 1, 0xFFFF, 0, 1, 1, 0), 'kind 0': rec(0, ''), 'kind 14': rec(14, 'I', 1), 'no step': rec(ACT, 'IIHBBH', 1, 2, 3, 0, 0, 0), 'step 4': rec(ACT, 'IIHBBH', 1, 2, 3, 4, 0, 0),
               'seat 4': rec(SEAT, 'BHB', 4, 1, 0), 'half on': rec(SEAT, 'BHB', 1, 1, 2), 'wish 0': rec(WISH, 'BBHIH', 1, 0, 1, 1, 1),
               'wish 7': rec(WISH, 'BBHIH', 1, 7, 1, 1, 1), 'nowhere': rec(STEER, 'BI6f', 1, 1, 1, 2, 3, float('inf'), 0, 0),
               'five numbers': rec(HIT, 'IIHHB' + 'iB' * 5, 2, 1, 5, 0, 5, *[1, 0] * 5), 'another number': rec(HIT, 'IIHHBiB', 2, 1, 5, 0, 1, 1, 8),
               'another result': rec(HIT, 'IIHHB', 2, 1, 5, 0x1000, 0), 'hit by nobody': rec(HIT, 'IIHHB', 2, 0, 5, 0, 0),
               'nine marks': rec(MARKS, '3B' + 'I8B' * 9, 9, 0, 0, *[1, 0, 0, 0, 0, 0, 0, 0, 0] * 9), 'chain 16': rec(MARKS, '3BI8B', 1, 0, 0, 1, *[0] * 6, 16, 0),
               'nobody\'s word': rec(MARKS, '3BH2B', 0, 1, 0, 40, 1, 1),
               'too many': move(39), 'no number': move(1, at=float('nan')),
               'film shown twice': rec(FILM, 'BB', 32, 3), 'no such door': rec(DOORS, 'HHBBHB', 1, 1, 0, 1, 0x5F, 0), 'an endless door': rec(DOORS, 'HHBBHB4f', 1, 1, 0, 1, 0x300, 1, 0, float('inf'), 1, 0),
               'more doors than fit': rec(DOORS, 'HHBB' + 'HB' * 51, 1, 1, 0, 51, *[0x100, 1] * 51), 'too many parts': rec(DOORS, 'HHBB', 257, 1, 0, 0),
               'endless': rec(UNIT_IN, 'I3H2B3f', 1, 0, 0, 0, 0, 0xFF, float('inf'), 0, 0)}
        for name, data in bad.items():
            self.assertEqual(self.read(data)[0], 0, name)

    def test_garbage(self):
        r, good, taken = random.Random(7), list(GOOD.values()), 0
        for _ in range(100_000):
            data = bytearray(r.choice(good))
            for _ in range(r.randrange(1, 4)):
                data[r.randrange(len(data))] = r.randrange(256)
            used, again = self.read(bytes(data))
            if used:
                taken += 1
                self.assertEqual(again, bytes(data[:used]))
        self.assertGreater(taken, 1000)


@native_test
class WorldTest(online.OnlineCase):
    def playing(self, **world):
        host = self.open()
        host.do('world', **world)
        friend, peer = self.join(host)
        return host, friend, peer

    def same(self, host, friend, timeout: float = 4):
        """Once the host's world stands still, the friend's table has to become the same."""
        truth, end = host.do('world', 'truth'), time.time() + timeout
        while (scene := friend.do('scene'))['units'] != truth and time.time() < end:
            time.sleep(0.02)
        self.maxDiff = None
        self.assertEqual(scene['units'], truth)
        self.assertEqual(scene['checks_bad'], 0)
        return scene

    def test_a_fight_looks_the_same_on_both_sides(self):
        host, friend, _ = self.playing(foes=8)
        self.same(host, friend)
        before = host.do('world', 'digest')
        time.sleep(0.3)
        self.assertEqual(host.do('world', 'digest'), before, 'the host only reads')
        for _ in range(60):
            for _ in range(5):
                host.do('world', 'fight', 5)
                time.sleep(0.02)
            self.same(host, friend)
        end = time.time() + 6
        while friend.do('scene')['checks_ok'] == 0 and time.time() < end:
            time.sleep(0.05)
        self.assertGreater(friend.do('scene')['checks_ok'], 0)
        self.assertRegex(friend.do('log'), r"online: the host's area 346, units \d+, comparisons right \d+, wrong 0, found here 0, not here 0, only here 0")

    def test_the_party_its_leader_and_another_area(self):
        host, friend, _ = self.playing()
        scene = self.same(host, friend)
        self.assertEqual((scene['location'], scene['layout'][:4], scene['leader']), (346, [0, 2, 3, 0xFFFF], 0))
        host.do('world', 'lead', 2, 0, 2, 3, 5)
        self.wait_scene(friend, lambda s: s['leader'] == 2 and s['layout'][:4] == [0, 2, 3, 5])
        host.do('world', 'lead', 0, 0, 5, 3, 2)
        time.sleep(0.3)
        self.assertEqual([u['member'] for u in self.same(host, friend)['units'].values() if u['member'] != 0xFFFF], [0, 5, 3], 'the same bodies, somebody else')
        host.do('world', 'go', 940, loading=True)
        time.sleep(0.2)
        self.assertEqual(friend.do('scene')['location'], 346)
        host.do('world', 'remove', 12)
        host.do('world', 'go', 940)
        after = self.wait_scene(friend, lambda s: s['location'] == 940)
        self.assertEqual(after['visit'], scene['visit'] + 1)
        self.same(host, friend)

    def wait_scene(self, friend, until, timeout: float = 4) -> dict:
        end = time.time() + timeout
        while not until(scene := friend.do('scene')):
            self.assertLess(time.time(), end, scene)
            time.sleep(0.02)
        return scene

    def test_a_status_cast_again_is_told(self):
        host, friend, _ = self.playing()
        host.do('world', 'set', 10, timed=1 << 18, left=[3000] * 32)
        self.same(host, friend)
        host.do('world', 'set', 10, left=[9000] * 32)
        number = str(host.do('world', 'truth').popitem()[1]['number'])
        self.assertTrue(number)
        self.same(host, friend, timeout=0.6)

    def test_a_hit_is_told_as_long_as_somebody_is_there(self):
        host = self.open()
        host.do('world', foes=2)
        host.do('world', 'hit', 1, 10, 0x96, 0, late=[(10, -1)])
        friend, peer = self.join(host)
        units = {k: v['number'] for k, v in self.same(host, friend)['units'].items()}
        self.assertEqual(friend.do('hits'), [], 'from before')
        host.do('world', 'hit', 1, 10, 0x96, 0x402, late=[(10, -77), (1, 5, 1, 1)])
        host.do('world', 'number', 1, -3)
        end = time.time() + 3
        while len(friend.do('hits')) < 2:
            self.assertLess(time.time(), end)
            time.sleep(0.01)
        (target, caster, action, result, numbers), poison = friend.do('hits')
        self.assertEqual((action, result, numbers), (0x96, 0x402, [[-77, 0], [5, 7]]))
        self.assertEqual(poison, [caster, 0, 0, 0xFFFF, [[-3, 0]]])
        self.assertEqual({target, caster} - set(units.values()), set())
        friend.do('command', 'CLOSE')
        host.wait(lambda s: not s['peers'])
        host.do('world', 'hit', 1, 10, 0x96)
        again, _ = self.join(host, name='Party Two')
        self.same(host, again)
        self.assertEqual(again.do('hits'), [])

    def test_somebody_who_comes_later_sees_everything(self):
        host, first, _ = self.playing(foes=4)
        host.do('world', 'fight', 40)
        self.same(host, first)
        second, _ = self.join(host, name='Party Two')
        for friend in (first, second):
            self.same(host, friend)
        self.assertEqual(first.status()['state'], 'JOINED')

    def test_more_units_than_the_table_holds(self):
        host, friend, _ = self.playing(foes=80)
        scene = self.wait_scene(friend, lambda s: s['count'] == 64)
        self.assertEqual((scene['checks_bad'], friend.status()['state']), (0, 'JOINED'))
        self.assertEqual(host.do('call', 'ILCT_OnlineLeftOut'), 3 + 80 - 64)

    def wait_world(self, friend, want: str, timeout: float = 6) -> dict:
        end = time.time() + timeout
        while (came := friend.do('came'))['hash'] != want:
            self.assertLess(time.time(), end, (came, friend.status()))
            time.sleep(0.02)
        return came

    def test_the_world_goes_to_everybody_who_comes_in(self):
        host = self.open()
        host.do('world', foes=4)
        host.do('world', 'save', 5)
        want = host.do('world', 'gathered')
        first, _ = self.join(host)
        came = self.wait_world(first, want)
        self.assertEqual((came['location'], came['world']), (346, first.do('scene')['world']))
        self.assertRegex(first.do('log'), r"online: the host's world came, area 346, KB \d+")
        host.do('world', 'save', 6)
        later = host.do('world', 'gathered')
        self.assertNotEqual(later, want)
        second, _ = self.join(host, name='Party Two')
        self.wait_world(second, later)
        self.assertEqual(first.do('came')['hash'], want, 'one who is in keeps playing')
        self.assertEqual((first.status()['state'], second.status()['state']), ('JOINED', 'JOINED'))

    def test_the_host_loads_another_save(self):
        host = self.open()
        host.do('world', foes=4)
        host.do('world', 'save', 5)
        friends = [self.join(host, name=name)[0] for name in ('Party One', 'Party Two')]
        old = [self.wait_world(f, host.do('world', 'gathered')) for f in friends]
        came_once = [f.do('log').count("online: the host's world came") for f in friends]
        self.assertEqual(came_once, [1, 1])
        host.do('world', 'save', 8)
        time.sleep(0.6)
        self.assertEqual([f.do('came') for f in friends], old, 'nothing is sent again while the same world goes on')
        host.do('call', 'ILCT_OnlineStartWorld')
        for friend, before in zip(friends, old):
            came = self.wait_world(friend, host.do('world', 'gathered'))
            self.assertEqual((came['world'], came['location']), (before['world'] + 1, 346))
            self.assertEqual(friend.do('scene')['world'], came['world'])
            self.same(host, friend)
            self.assertEqual(friend.do('log').count("online: the host's world came"), 2)

    def test_no_world_goes_out_of_a_scene(self):
        host = self.open()
        host.do('world', foes=2)
        host.do('world', 'save', 9)
        host.do('world', 'screen')
        host.do('call', 'ILCT_OnlineForceField', 0)
        friend, _ = self.join(host)
        self.same(host, friend)
        time.sleep(0.6)
        self.assertIsNone(friend.do('came')['hash'])
        host.do('call', 'ILCT_OnlineForceField', 1)
        self.wait_world(friend, host.do('world', 'gathered'))

    def test_a_level_gained(self):
        host, friend, _ = self.playing()
        self.same(host, friend)
        host.do('world', 'set', 1, level=57)
        self.wait_scene(friend, lambda s: any(u['level'] == 57 for u in s['units'].values()))
        self.same(host, friend)

    def test_a_world_that_cannot_be_read_now_comes_later(self):
        host = self.open()
        host.do('world', foes=2)
        host.do('world', 'save', 7)
        host.do('world', 'second_set', True)
        friend, _ = self.join(host)
        time.sleep(0.8)
        self.assertEqual((friend.do('came')['hash'], friend.status()['state']), (None, 'JOINED'))
        host.do('world', 'second_set', False)
        self.wait_world(friend, host.do('world', 'gathered'))

    def test_a_host_who_sends_damage_is_left(self):
        folder = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(folder.cleanup)
        area, unknown = GOOD['area'], unit(9)
        for stream, reliable, data in ((0, 1, area + unknown), (0, 1, b'\x05\xff\xff'), (0, 1, move(1)), (1, 0, area), (0, 1, area + rec(UNIT_OUT, 'I', 9)),
                                       (2, 1, bytes(40)), (0, 1, area + area), (0, 1, area + GOOD['check'] * 2), (0, 1, area + GOOD['party'] * 750)):
            with self.subTest(data=data[:12]):
                self.port = net_support.free_port()
                host = net_api.Net(shutil.copy(net_dll(), Path(folder.name) / f'{self.port}.dll'))
                net_api.stay_on_this_pc(host, self.port, [])
                self.addCleanup(lambda net=host: net.close())   # keeps its patched imports alive
                self.assertEqual(host.host(1, CODE.encode(), b'Host One', online.OnlineSessionTest.build_id().encode()), 0)
                friend = self.game()
                self.assertEqual(friend.connect(self.port), 0)
                end, inside = time.time() + 8, 0
                while (state := friend.status())['state'] != 'OFF' or not inside:
                    self.assertLess(time.time(), end, state)
                    for e in host.events():
                        if e['kind'] == 'ASKS':
                            host.answer(e['peer'], 1, online.PLAY)
                        elif e['kind'] == 'PEER_IN':
                            inside = e['peer']
                    if inside:   # one that may be lost comes again
                        host.send(inside, stream, data, len(data), reliable)
                    time.sleep(0.005)
                self.assertEqual(state['text'], 'The other game sent something wrong. Try again.')
                self.assertEqual(friend.do('scene')['entered'], 0)

    def test_what_a_scan_costs_the_host(self):
        from coop_online_world import World
        dll, worst = ctypes.WinDLL(str(coop_dll())), 0
        for foes in (0, 20, 60):
            world, out = World(dll, foes=foes), (ctypes.c_uint64 * 3)()
            dll.ILCT_OnlineWatchCost(ctypes.c_uint64(world.image.base), 2000, out)
            print(f'\nA scan of {foes + 3} units, ten a second: mean {out[0] / 1000:.1f} us, worst {out[1] / 1000:.1f} us, {out[2]} records')
            self.assertGreater(out[2], 200)
            worst = max(worst, out[0])
            world.image.close()
        self.assertLess(worst / 1000, 100)


if __name__ == '__main__':
    unittest.main()
