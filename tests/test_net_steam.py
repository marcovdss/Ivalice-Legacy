from __future__ import annotations

import hashlib
import json
import os
import re
import time
import unittest

from net_api import C, NET
from net_support import CAN_BUILD, LAN, PASSWORD, STEAM, Peer, join, module_path, standin_path, stretched

ALLOWED = json.loads((NET / 'pe-allowlist.json').read_text(encoding='utf-8'))
FIRST_USER = 76561197960265728 + 1000


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class SteamTest(unittest.TestCase):
    def setUp(self):
        self.section = f'Local\\iln-standin-{os.getpid()}-{self.id().rsplit(".", 1)[-1]}'
        self.addCleanup(Peer.close_all)

    def peer(self, user: int, **options) -> Peer:
        return Peer(0, steam=str(standin_path()), section=self.section, user=user, **options)

    def check_clean(self, *peers):
        for peer in peers:
            self.assertEqual(peer.do('standin_forbidden'), 0)
            self.assertEqual(peer.do('standin_wrong'), 0)

    def test_without_steam_the_route_says_so(self):
        plain, sleeping = Peer(0), self.peer(-1)
        for peer in (plain, sleeping):
            for order in ('host', 'connect'):
                self.assertEqual(getattr(peer, order)(route=STEAM), C['ILN_E_START'])
                info = peer.do('info')
                self.assertEqual((info['last_error'], info['last_error_text'], info['state']),
                                 (C['ILN_NO_STEAM'], 'Steam is not running.', C['ILN_IDLE']))
        self.check_clean(sleeping)

    def test_four_users_meet_by_password_and_talk(self):
        host, friends = self.peer(0), [self.peer(i) for i in (1, 2, 3)]
        self.assertEqual(host.host(route=STEAM), 0)
        self.assertEqual(host.wait('STATE')['state'], C['ILN_OPENING'])
        self.assertEqual(host.wait('STATE')['state'], C['ILN_HOSTING'])
        peers = [join(host, f, route=STEAM, name=f'Friend {i}', rights=i) for i, f in enumerate(friends)]
        for i, friend in enumerate(friends):
            self.assertEqual(friend.send(b'hello %d' % i, peer=0), 0)
        for _ in friends:
            host.wait('MESSAGE')
        self.assertEqual({e['peer']: e['data'] for e in host.messages()}, {p: b'hello %d' % i for i, p in enumerate(peers)})
        host.do('send_big', peers[1], 0, 'image', 350_000)
        big = friends[1].wait('MESSAGE', timeout=20)
        self.assertEqual(big['sha'], hashlib.sha256(hashlib.shake_128(b'image').digest(350_000)).hexdigest())
        self.assertEqual(host.do('standin_lobbies'), 1)
        self.check_clean(host, *friends)
        for friend in friends:
            friend.do('close')
            host.wait('PEER_OUT', reason=C['ILN_LEFT'])
        host.do('close')
        self.assertEqual(host.do('standin_lobbies'), 0)
        self.assertEqual([p.do('standin_open_ends') for p in (host, *friends)], [0] * 4)
        self.check_clean(host, *friends)

    def test_other_password_finds_no_lobby(self):
        host, friend = self.peer(0, speed=20, tick=0.004), self.peer(1, speed=20, tick=0.004)
        host.host(route=STEAM)
        host.wait('STATE', state=C['ILN_HOSTING'])
        friend.connect(route=STEAM, password='something else')
        friend.wait('ERROR', reason=C['ILN_NOT_FOUND'])
        self.assertEqual(host.do('info')['packets_in'], 0)
        self.check_clean(host, friend)

    def test_a_failed_session_keeps_the_place(self):
        host, friend = self.peer(0), self.peer(1)
        host.host(route=STEAM)
        peer = join(host, friend, route=STEAM, rights=6)
        host.do('standin_fail', 0, 1)
        host.wait('PEER_OUT', peer=peer, reason=C['ILN_LOST'], timeout=2)
        friend.wait('STATE', state=C['ILN_IDLE'], reason=C['ILN_LOST'], timeout=2)
        friend.connect(route=STEAM)
        self.assertEqual(host.wait('PEER_IN', peer=peer)['returned'], 1)
        self.assertEqual(friend.wait('PEER_IN')['rights'], 6)
        self.check_clean(host, friend)

    def test_a_session_that_never_opens_is_an_error(self):
        host, friend = self.peer(0, tick=0.2), self.peer(1)
        host.host(route=STEAM)
        host.wait('STATE', state=C['ILN_HOSTING'])
        friend.connect(route=STEAM)
        time.sleep(0.1)
        friend.do('standin_fail', 0, 1)
        friend.wait('ERROR', reason=C['ILN_STEAM_FAILED'])
        self.check_clean(host, friend)

    def test_a_stranger_outside_the_lobby_is_not_accepted(self):
        host, stranger = self.peer(0), self.peer(1)
        host.host(route=STEAM)
        host.wait('STATE', state=C['ILN_HOSTING'])
        for _ in range(5):
            stranger.do('steam_send', FIRST_USER, 'knock')
        time.sleep(0.5)
        self.assertEqual(host.do('info')['packets_in'], 0)

    def test_a_lobby_that_lost_its_host_is_left_alone(self):
        host, friend, late = self.peer(0), self.peer(1), self.peer(2, speed=20, tick=0.004)
        host.host(route=STEAM)
        join(host, friend, route=STEAM)
        host.kill()
        friend.do('standin_gone', 0)
        late.connect(route=STEAM)
        late.wait('ERROR', reason=C['ILN_NOT_FOUND'])
        self.assertEqual(friend.do('info')['packets_bad'], 0)
        self.check_clean(friend, late)

    def test_closing_before_steam_answers_leaves_no_lobby_behind(self):
        host, friend = self.peer(0, delay=30), self.peer(1, delay=30)
        host.host(route=STEAM)
        host.do('close')
        self.assertEqual(host.do('standin_lobbies'), 1)
        time.sleep(1)
        self.assertEqual((host.do('standin_lobbies'), host.do('standin_open_ends')), (0, 0))
        self.assertEqual(host.host(route=STEAM), 0)
        host.wait('STATE', state=C['ILN_HOSTING'])
        friend.connect(route=STEAM)
        time.sleep(0.7)
        friend.do('close')
        time.sleep(1)
        self.assertEqual(friend.do('standin_open_ends'), 0)
        host.do('close')
        self.assertEqual(host.do('standin_lobbies'), 0)
        self.check_clean(host, friend)

    def test_only_the_listed_functions_are_looked_up(self):
        host, friend, lan = self.peer(0), self.peer(1), self.peer(2)
        host.host(route=STEAM)
        join(host, friend, route=STEAM)
        for peer in (host, friend):
            self.assertEqual(sorted(peer.do('looked_up')), ALLOWED['steamExports'])
        lan.connect('127.0.0.1:9', route=LAN)
        self.assertEqual(lan.do('looked_up'), [])
        forbidden = re.compile(r'Init|RestartApp|RunCallbacks|Shutdown|Ticket|Subscribed|License|Dlc|ISteamUser|ISteamApps|GameServer', re.I)
        self.assertEqual([n for n in ALLOWED['steamExports'] if forbidden.search(n)], [])
        self.assertEqual(sorted({m.decode() for m in re.findall(rb'Steam(?:API|Internal|Client)\w*', module_path().read_bytes())}),
                         ALLOWED['steamExports'])

    def test_the_lobby_shows_the_tag_and_never_the_password(self):
        host = self.peer(0)
        host.host(route=STEAM)
        host.wait('STATE', state=C['ILN_HOSTING'])
        import mmap
        view = mmap.mmap(-1, 4096, self.section, mmap.ACCESS_READ)
        shown = view[:]
        view.close()
        self.assertIn(stretched(PASSWORD)[0].hex().encode(), shown)
        self.assertNotIn(PASSWORD.encode(), shown)


if __name__ == '__main__':
    unittest.main()
