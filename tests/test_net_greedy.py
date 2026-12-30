from __future__ import annotations

import ctypes
import os
import time
import unittest

from net_api import ALL, C
from net_support import CAN_BUILD, Room, loose


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class RoomCase(unittest.TestCase):
    def setUp(self):
        self.room = Room(self)


class QueueTest(RoomCase):
    """One peer that does not play by the rules costs the others nothing."""

    def talking(self, stranger):
        last = [0.0]

        def ping():
            if time.time() - last[0] > 0.05:
                last[0] = time.time()
                stranger.send(stranger.sealed(b'\x04'))
        return ping

    def test_a_full_queue_drops_its_owner_and_not_the_broadcast(self):
        room = self.room
        host, _ = room.game(), room.game()
        room.host()
        room.join(1)
        evil, peer = room.enter()
        block, sent, ping = b'x' * 65536, 0, self.talking(evil)
        end = time.time() + 12
        while time.time() < end and sent < 75:
            if host.info()['peers'][0]['queued'] < 1 << 20:
                self.assertEqual(host.send(ALL, sent % 8, block, len(block), 1), 0)
                sent += 1
            ping()
            room.step()
            time.sleep(0.001)
        self.assertEqual(sent, 75)
        room.run(lambda i, e: len(room.of(1, 'MESSAGE')) == sent)
        self.assertEqual(len(room.of(1, 'MESSAGE')), sent)
        self.assertEqual([(e['peer'], e['reason']) for e in room.of(0, 'PEER_OUT')], [(peer, C['ILN_LOST'])])

    def test_a_peer_that_confirms_nothing_for_twenty_seconds_is_dropped(self):
        room = self.room
        host = room.game(speed=10)
        room.host()
        evil, peer = room.enter()
        host.send(peer, 0, b'x', 1, 1)
        began = time.time()
        out = room.run(lambda i, e: e['kind'] == 'PEER_OUT', seconds=5, each=self.talking(evil))
        self.assertEqual((out['peer'], out['reason']), (peer, C['ILN_LOST']))
        self.assertGreater((time.time() - began) * 10, 18)
        self.assertLess((time.time() - began) * 10, 28)

    def test_a_friend_who_stands_still_for_25_seconds_is_not_stuck(self):
        room = self.room
        host, _ = room.game(speed=10), room.game(speed=10)
        room.host()
        room.join(1)
        host.send(ALL, 0, b'x' * 5000, 5000, 1)
        end = time.time() + 2.5
        while time.time() < end:
            room.log += [(0, e) for e in host.events()]
            time.sleep(0.005)
        self.assertTrue(room.run(lambda i, e: i == 1 and e['kind'] == 'MESSAGE', seconds=2))
        self.assertEqual(room.of(0, 'PEER_OUT') + room.of(1, 'PEER_OUT'), [])

    def test_a_host_that_reads_slowly_keeps_the_friend_and_the_newest_positions(self):
        room = self.room
        host, friend = room.game(), room.game()
        room.host()
        peer = room.join(1)
        seen = []

        def read(most):
            for i in range(host.poll(host.buffer, most)):
                e = host.buffer[i]
                seen.append((e.kind, e.peer, e.reliable, ctypes.string_at(e.data, e.len) if e.len else b''))
        for number in range(3000):
            self.assertEqual(friend.send(0, 0, number.to_bytes(4, 'little'), 4, 0), 0)
            if number % 100 == 0:
                self.assertEqual(friend.send(0, 1, number.to_bytes(4, 'little'), 4, 1), 0)
            friend.events()
            if number % 10 == 0:
                read(1)
        end = time.time() + 2
        while time.time() < end:
            friend.events()
            read(64)
        self.assertNotIn(C['ILN_EV_PEER_OUT'], [kind for kind, *_ in seen])
        self.assertEqual([p['peer'] for p in host.info()['peers']], [peer])
        loose_ones = [int.from_bytes(data, 'little') for kind, _, reliable, data in seen if kind == C['ILN_EV_MESSAGE'] and not reliable]
        kept = [int.from_bytes(data, 'little') for kind, _, reliable, data in seen if kind == C['ILN_EV_MESSAGE'] and reliable]
        self.assertEqual(loose_ones, sorted(set(loose_ones)))
        self.assertGreater(len(set(loose_ones) & set(range(2600, 3000))), 390)
        self.assertEqual(kept, list(range(0, 3000, 100)))

    def test_every_accepted_queue_arrives(self):
        room, most = self.room, 1 << 20
        host, _ = room.game(), room.game()
        data = bytes(most)
        for sizes in ([most] * 3 + [most - 16], [most] * 3 + [most - 1200], [most // 2] * 7 + [most // 2 - 32]):
            with self.subTest(sizes=sizes[-1]):
                room.host()
                room.join(1)
                room.run(seconds=0.3)
                room.log.clear()
                self.assertEqual([host.send(ALL, i, data, n, 1) for i, n in enumerate(sizes)], [0] * len(sizes))
                self.assertEqual(host.send(1, 0, data, 2000, 1), C['ILN_E_BUSY'])
                room.run(lambda i, e: len(room.of(1, 'MESSAGE')) == len(sizes) or e['kind'] == 'PEER_OUT', seconds=30)
                self.assertEqual(sorted((e['stream'], len(e['data'])) for e in room.of(1, 'MESSAGE')), list(enumerate(sizes)))
                for game in room.games:
                    game.close()

    def test_rights_changes_do_not_pile_up(self):
        room = self.room
        host, _ = room.game(), room.game()
        room.host()
        room.join(1)
        sent = 0
        end = time.time() + 40
        while time.time() < end and sent < 22000 and not room.of(1, 'PEER_OUT'):
            if host.info()['peers'][0]['queued'] < 3000:
                for _ in range(120):
                    sent += 1
                    host.rights(1, sent)
            room.step()
        self.assertEqual(sent, 22000 + (-22000 % 120))
        room.run(lambda i, e: e['kind'] == 'RIGHTS' and e['rights'] == sent)
        self.assertEqual(len(room.of(1, 'RIGHTS')), sent)


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class FloodTest(RoomCase):
    """A flood costs the game a fixed share of the frame, few events and little memory."""
    # 0.1 ms to receive, then what a poll sends anyway. Other work on this PC may double it.
    MOST = 200

    def timed(self, fill, polls: int = 60) -> list[float]:
        host, out = self.room.games[0], []
        for _ in range(polls):
            fill()
            began = time.perf_counter()
            host.poll(host.buffer, 64)
            out.append((time.perf_counter() - began) * 1e6)
        return sorted(out)

    def report(self, name: str, times: list[float]) -> float:
        mean = sum(times) / len(times)
        print(f'\n{name}: mean {mean:.0f} us, median {times[len(times) // 2]:.0f} us, worst {times[-1]:.0f} us')
        return mean

    def memory(self) -> int:
        counters = (ctypes.c_size_t * 10)(80)
        ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(-1), counters, 80)
        return counters[9]

    def test_poll_time_under_a_flood_of_greetings(self):
        room = self.room
        room.game()
        room.host()
        stranger = room.stranger()

        def fill():
            for _ in range(128):
                stranger.nonce = os.urandom(16)
                stranger.send(stranger.hello())
        room.run(seconds=0.1)
        self.assertLess(self.report('128 greetings a frame', self.timed(fill)), self.MOST)

    def test_poll_time_under_a_flood_from_a_friend(self):
        room = self.room
        room.game()
        room.host()
        evil, peer = room.enter()
        numbers = iter(range(1, 1 << 30))

        def fill():
            for _ in range(128):
                evil.send(evil.sealed(loose(0, next(numbers), b'x' * 1000)))
        times = self.timed(fill)
        self.assertLess(self.report('128 full packets a frame', times), self.MOST)
        self.assertEqual(room.games[0].info()['peers'][0]['peer'], peer)

    def test_empty_messages_cost_little_memory_and_hide_nobody(self):
        room = self.room
        host, friend = room.game(), room.game()
        room.host()
        room.join(1)
        evil, peer = room.enter()
        numbers = iter(range(1, 1 << 30))
        packets = [evil.sealed(b''.join(loose(0, next(numbers), b'') for _ in range(64))) for _ in range(128)]
        before = self.memory()
        for packet in packets:
            evil.send(packet)
        friend.send(0, 3, b'me too', 6, 0)
        friend.events()
        # The caller reads one event a frame, so everything else has to wait inside the module.
        times = []
        for _ in range(200):
            began = time.perf_counter()
            count = host.poll(host.buffer, 1)
            times.append((time.perf_counter() - began) * 1e6)
            e = host.buffer[0]
            if count and e.stream == 3:
                break
        self.assertEqual((e.stream, ctypes.string_at(e.data, e.len)), (3, b'me too'))
        self.assertLess(self.report('empty messages', sorted(times)), self.MOST)
        for _ in range(300):
            host.poll(host.buffer, 1)
        self.assertLess(self.memory() - before, 2 << 20)
        waiting = 0
        while count := host.poll(host.buffer, 64):
            events = [(host.buffer[i].kind, host.buffer[i].peer, host.buffer[i].reason) for i in range(count)]
            waiting += count
        self.assertLess(waiting, 1100)
        self.assertEqual(events[-1], (C['ILN_EV_PEER_OUT'], peer, C['ILN_BAD_DATA']))

    def test_more_than_64_messages_in_a_packet_are_refused(self):
        room = self.room
        room.game()
        room.host()
        for count, reason in ((64, None), (65, C['ILN_BAD_DATA'])):
            evil, peer = room.enter()
            evil.send(evil.sealed(b''.join(loose(0, i + 1, b'') for i in range(count))))
            out = room.run(lambda i, e: e['kind'] == 'PEER_OUT', seconds=0.3)
            self.assertEqual(out and out['reason'], reason)


if __name__ == '__main__':
    unittest.main()
