from __future__ import annotations

import time
import unittest

from net_api import ALL, C
from net_support import CAN_BUILD, Room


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
                self.assertEqual(host.send(ALL, 0, block, len(block), 1), 0)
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


if __name__ == '__main__':
    unittest.main()
