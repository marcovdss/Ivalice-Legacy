from __future__ import annotations

import time
import unittest

from net_api import C
from net_support import CAN_BUILD, LAN, LOCAL, PASSWORD, Line, Peer, free_port, join


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class NetCase(unittest.TestCase):
    def setUp(self):
        self.port = free_port()
        self.addCleanup(Peer.close_all)

    def peer(self, **options) -> Peer:
        return Peer(self.port, **options)

    def line(self, **faults) -> Line:
        line = Line(self.port, **faults)
        self.addCleanup(line.close)
        return line

    def here(self) -> str:
        return f'127.0.0.1:{self.port}'


class JoinTest(NetCase):
    def test_right_password_joins_and_talks_both_ways(self):
        host, friend = self.peer(), self.peer()
        self.assertEqual(host.host(), 0)
        self.assertEqual(friend.connect(self.here()), 0)
        asks = host.wait('ASKS')
        self.assertEqual(asks['text'], 'Friend One')
        self.assertEqual(friend.wait('STATE', state=C['ILN_ASKING'])['state'], C['ILN_ASKING'])
        self.assertEqual(host.send(b'early'), 0)
        self.assertEqual(friend.send(b'early'), C['ILN_E_STATE'])
        self.assertEqual(host.do('answer', asks['peer'], 1, 5), 0)
        self.assertEqual(host.wait('PEER_IN')['rights'], 5)
        inside = friend.wait('PEER_IN')
        self.assertEqual((inside['rights'], inside['text'], inside['size'], inside['returned']), (5, 'Host One', 32, 0))
        host.send(b'to you', stream=3)
        friend.send(b'to me', peer=0, stream=7, reliable=0)
        got = friend.wait('MESSAGE')
        self.assertEqual((got['data'], got['stream'], got['reliable'], got['peer']), (b'to you', 3, 1, 0))
        got = host.wait('MESSAGE')
        self.assertEqual((got['data'], got['stream'], got['reliable'], got['peer']), (b'to me', 7, 0, asks['peer']))

    def test_joins_under_loss(self):
        for seed in range(4):
            with self.subTest(seed=seed):
                line = self.line(loss=0.3, double=0.2, late=0.05, seed=seed)
                host, friend = self.peer(), self.peer()
                host.host()
                join(host, friend, line.address)
                host.send(b'x' * 5000)
                self.assertEqual(friend.wait('MESSAGE')['size'], 5000)
                Peer.close_all()


if __name__ == '__main__':
    unittest.main()
