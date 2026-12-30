from __future__ import annotations

import base64
import time
import unittest

from net_api import C
from net_support import CAN_BUILD, LOCAL, Line, Peer, Stranger, free_port, join

FAST = {'speed': 20, 'tick': 0.004}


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

    def test_search_finds_the_host_without_an_address(self):
        host, friend = self.peer(), self.peer()
        host.host()
        join(host, friend)
        self.assertIn(0xFFFFFFFF, friend.do('sent_to'))
        self.assertEqual(host.do('sent_to'), [])

    def test_local_route_joins_and_never_searches_the_network(self):
        host, friend = self.peer(), self.peer()
        host.host(route=LOCAL)
        join(host, friend, route=LOCAL)
        self.assertEqual(friend.do('sent_to'), [])

    def test_other_version_is_refused_and_names_both(self):
        host, friend = self.peer(), self.peer()
        host.host(build='legacy-0.2.0')
        friend.connect(self.here(), build='legacy-0.3.0')
        for side in (host, friend):
            error = side.wait('ERROR', reason=C['ILN_VERSION'])
            self.assertEqual((error['host_build'], error['friend_build']), ('legacy-0.2.0', 'legacy-0.3.0'))
        friend.wait('STATE', state=C['ILN_IDLE'], reason=C['ILN_VERSION'])
        self.assertEqual([e for e in host.log if e['kind'] == 'ASKS'], [])

    def test_host_refuses(self):
        host, friend = self.peer(**FAST), self.peer(**FAST)
        host.host()
        friend.connect(self.here())
        peer = host.wait('ASKS')['peer']
        self.assertEqual(host.do('answer', peer, 0, 0), 0)
        host.wait('PEER_OUT', peer=peer, reason=C['ILN_REFUSED'])
        friend.wait('PEER_OUT', reason=C['ILN_REFUSED'])
        self.assertEqual(friend.do('info')['state'], C['ILN_IDLE'])
        self.assertEqual(host.do('answer', peer, 1, 0), C['ILN_E_PEER'])
        friend.connect(self.here())
        friend.wait('PEER_OUT', reason=C['ILN_REFUSED'], timeout=2)
        time.sleep(0.6)
        join(host, friend, self.here())

    def test_no_answer_in_a_minute_is_a_refusal(self):
        host, friend = self.peer(**FAST), self.peer(**FAST)
        host.host()
        friend.connect(self.here())
        asked = host.wait('ASKS')
        out = host.wait('PEER_OUT', reason=C['ILN_NO_ANSWER'])
        self.assertGreater((out['at'] - asked['at']) * 20, 55)
        self.assertLess((out['at'] - asked['at']) * 20, 75)
        friend.wait('PEER_OUT', reason=C['ILN_NO_ANSWER'])

    def test_rights_change_while_playing(self):
        host, friend = self.peer(), self.peer()
        host.host()
        peer = join(host, friend, self.here(), rights=1)
        self.assertEqual(host.do('rights', peer, 7), 0)
        self.assertEqual(friend.wait('RIGHTS')['rights'], 7)
        self.assertEqual(friend.do('info')['peers'][0]['rights'], 7)
        self.assertEqual(friend.do('rights', 0, 1), C['ILN_E_STATE'])

    def test_kick(self):
        host, friend = self.peer(), self.peer()
        host.host()
        peer = join(host, friend, self.here())
        self.assertEqual(host.do('kick', peer), 0)
        host.wait('PEER_OUT', peer=peer, reason=C['ILN_KICKED'])
        friend.wait('PEER_OUT', reason=C['ILN_KICKED'])
        self.assertEqual(host.do('kick', peer), C['ILN_E_PEER'])
        friend.connect(self.here())
        friend.wait('PEER_OUT', reason=C['ILN_KICKED'])
        self.assertEqual(len([e for e in host.log if e['kind'] == 'ASKS']), 1)

    def test_friend_leaves(self):
        host, friend = self.peer(), self.peer()
        host.host()
        peer = join(host, friend, self.here())
        friend.do('close')
        host.wait('PEER_OUT', peer=peer, reason=C['ILN_LEFT'], timeout=2)
        self.assertEqual(host.do('info')['peers'], [])
        friend.connect(self.here())
        host.wait('ASKS')

    def test_host_leaves(self):
        host, friend = self.peer(), self.peer()
        host.host()
        join(host, friend, self.here())
        host.do('close')
        friend.wait('PEER_OUT', reason=C['ILN_LEFT'], timeout=2)
        friend.wait('STATE', state=C['ILN_IDLE'], reason=C['ILN_LEFT'])

    def test_four_games_and_a_fifth_is_told_the_party_is_full(self):
        host, friends = self.peer(), [self.peer() for _ in range(3)]
        host.host()
        peers = [join(host, f, self.here(), name=f'Friend {i}') for i, f in enumerate(friends)]
        self.assertEqual(len(set(peers)), 3)
        host.send(b'all of you')
        for friend in friends:
            self.assertEqual(friend.wait('MESSAGE')['data'], b'all of you')
        for i, friend in enumerate(friends):
            friend.send(b'from %d' % i, peer=0)
        for _ in friends:
            host.wait('MESSAGE')
        self.assertEqual({e['peer']: e['data'] for e in host.messages()}, {peer: b'from %d' % i for i, peer in enumerate(peers)})
        fifth = self.peer()
        fifth.connect(self.here())
        fifth.wait('ERROR', reason=C['ILN_FULL'])
        self.assertEqual(sorted(p['name'] for p in host.do('info')['peers']), ['Friend 0', 'Friend 1', 'Friend 2'])

    def test_second_host_on_one_port(self):
        first, second = self.peer(), self.peer()
        self.assertEqual(first.host(), 0)
        self.assertEqual(second.host(), C['ILN_E_START'])
        self.assertEqual(second.do('info')['last_error'], C['ILN_PORT_TAKEN'])
        self.assertEqual(first.host(), C['ILN_E_STATE'])


class PasswordTest(NetCase):
    def test_wrong_password_is_told_every_time_and_never_locks_the_right_one_out(self):
        host, friend = self.peer(**FAST), self.peer(**FAST)
        host.host()
        for _ in range(4):
            friend.connect(self.here(), password='something else')
            friend.wait('ERROR', reason=C['ILN_WRONG_PASSWORD'], timeout=3)
        join(host, friend, self.here())
        self.assertEqual(len([e for e in host.log if e['kind'] == 'ASKS']), 1)

    def test_search_with_a_wrong_password_finds_nobody(self):
        host, friend = self.peer(**FAST), self.peer(**FAST)
        host.host()
        friend.connect(password='something else')
        friend.wait('ERROR', reason=C['ILN_NOT_FOUND'])

    def test_a_playing_friend_is_not_hurt_by_someone_guessing(self):
        host, friend = self.peer(), self.peer()
        host.host()
        join(host, friend, self.here())
        for i in range(5):
            stranger = Stranger(self.port, keys=(bytes([i]) * 16, bytes(32)))
            self.addCleanup(stranger.close)
            stranger.send(stranger.hello())
            self.assertEqual(stranger.receive(0.3)[:5], b'ILN1\x03')
        friend.send(b'still here', peer=0)
        self.assertEqual(host.wait('MESSAGE')['data'], b'still here')


class ReturnTest(NetCase):
    def broken(self):
        line = self.line()
        host, friend = self.peer(**FAST), self.peer(**FAST)
        host.host()
        peer = join(host, friend, line.address, rights=3)
        line.cut = True
        cut = time.time()
        time.sleep(0.6)
        for side in (host, friend):
            self.assertGreater(side.do('info')['peers'][0]['silent_ms'], 9000)
        lost = host.wait('PEER_OUT', peer=peer, reason=C['ILN_LOST'])
        self.assertGreater((lost['at'] - cut) * 20, 27)
        friend.wait('STATE', state=C['ILN_FINDING'], reason=C['ILN_LOST'])
        self.assertEqual([p['present'] for p in host.do('info')['peers']], [0])
        self.assertEqual(host.send(b'gone', peer=peer), C['ILN_E_PEER'])
        self.assertEqual(friend.send(b'gone', peer=0), C['ILN_E_STATE'])
        return line, host, friend, peer, lost

    def back(self, host, friend, peer) -> dict:
        host.wait('PEER_IN', peer=peer, returned=1)
        came = friend.wait('PEER_IN', returned=1)
        time.sleep(0.3)
        for side in (host, friend):
            side.pull()
            self.assertEqual(len([e for e in side.log if e['kind'] == 'PEER_IN']), 2)
        self.assertEqual(len([e for e in host.log if e['kind'] == 'ASKS']), 1)
        self.assertEqual([e for e in friend.log if e['kind'] in ('PEER_OUT', 'ERROR')], [])
        return came

    def test_back_within_a_minute_without_a_call_or_a_question(self):
        line, host, friend, peer, _ = self.broken()
        host.do('rights', peer, 9)
        time.sleep(1.5)
        line.cut = False
        self.back(host, friend, peer)
        self.assertEqual(friend.do('info')['peers'][0]['rights'], 9)
        host.send(b'welcome back', peer=peer)
        self.assertEqual(friend.wait('MESSAGE')['data'], b'welcome back')

    def test_after_a_minute_both_give_up(self):
        line, host, friend, peer, lost = self.broken()
        free = host.wait('PLACE_FREE', peer=peer)
        self.assertGreater((free['at'] - lost['at']) * 20, 55)
        out = friend.wait('PEER_OUT', reason=C['ILN_LOST'])
        self.assertGreater((out['at'] - lost['at']) * 20, 50)
        friend.wait('STATE', state=C['ILN_IDLE'], reason=C['ILN_LOST'])
        line.cut = False
        friend.connect(line.address)
        self.assertNotEqual(host.wait('ASKS')['peer'], peer)

    def test_a_host_that_stands_still_for_eleven_seconds_loses_nobody(self):
        host, friend = self.peer(speed=10, tick=0.004), self.peer(speed=10, tick=0.004)
        host.host()
        join(host, friend, self.here())
        for i in range(3):
            stranger = Stranger(self.port, keys=(bytes([i]) * 16, bytes(32)))
            self.addCleanup(stranger.close)
            stranger.send(stranger.hello())
        host.order('stall', 1.1)
        time.sleep(0.9)
        self.assertGreater(friend.do('info')['peers'][0]['silent_ms'], 7000)
        friend.send(b'awake?', peer=0)
        host.answer()
        self.assertEqual(host.wait('MESSAGE')['data'], b'awake?')
        time.sleep(0.2)
        self.assertLess(friend.do('info')['peers'][0]['silent_ms'], 4000)
        self.assertEqual([e for e in host.log + friend.log if e['kind'] == 'PEER_OUT' or e['reason']], [])

    def test_after_a_pause_of_thirty_five_seconds_the_friend_is_back_by_itself(self):
        for who in ('host', 'friend'):
            with self.subTest(stands_still=who):
                self.port = free_port()
                host, friend = self.peer(speed=10, tick=0.004), self.peer(speed=10, tick=0.004)
                host.host()
                peer = join(host, friend, self.here())
                sleeper = host if who == 'host' else friend
                sleeper.do('stall', 3.5)
                woke = time.time()
                self.assertLess((self.back(host, friend, peer)['at'] - woke) * 10, 12)

    def test_killed_game_comes_back_with_its_token(self):
        host, friend = self.peer(), self.peer()
        host.host()
        friend.connect(self.here())
        peer = host.wait('ASKS')['peer']
        host.do('answer', peer, 1, 2)
        token = friend.wait('PEER_IN')['data']
        friend.kill()
        again = self.peer()
        self.assertEqual(again.do('token', base64.b64encode(token).decode()), 0)
        again.connect(self.here())
        host.wait('PEER_OUT', peer=peer, reason=C['ILN_LOST'])
        self.assertEqual(host.wait('PEER_IN', peer=peer)['returned'], 1)
        self.assertEqual(again.wait('PEER_IN')['rights'], 2)

    def test_killed_game_is_noticed_and_a_new_one_asks(self):
        host, friend = self.peer(**FAST), self.peer(**FAST)
        host.host()
        peer = join(host, friend, self.here())
        friend.kill()
        host.wait('PEER_OUT', peer=peer, reason=C['ILN_LOST'], timeout=4)
        again = self.peer(**FAST)
        again.connect(self.here())
        host.wait('ASKS')


if __name__ == '__main__':
    unittest.main()
