from __future__ import annotations

import hashlib
import json
import os
import re
import subprocess
import sys
import time
import unittest

from net_api import C, NET
from net_support import CAN_BUILD, LAN, PASSWORD, STEAM, Peer, join, module_path, standin_path, stretched

ALLOWED = json.loads((NET / 'pe-allowlist.json').read_text(encoding='utf-8'))
FIRST_USER = 76561197960265728 + 1000
SILENT, DENIES = 1, 2
UNLOAD = """
import ctypes, sys
from net_api import Net, kernel32
module, steam, section, order = sys.argv[1:]
steam = ctypes.CDLL(steam)
steam.standin_open(section.encode(), 0, 30)
net = Net(module)
print(net.host(2, b'pw', b'name', b'build') if order == 'host' else net.connect(2, b'pw', b'name', b'build', None))
net.close()
for _ in range(3):
    kernel32.FreeLibrary(ctypes.c_void_p(net.dll._handle))
for _ in range(40):
    steam.standin_run()
print('survived')
"""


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

    def test_the_own_name(self):
        plain, sleeping, awake = Peer(0), self.peer(-1), self.peer(0)
        for peer in (plain, sleeping):
            self.assertEqual(peer.do('own_name', 64), [0, '', '????????'], 'no Steam, no name')
        self.assertEqual(plain.do('looked_up'), [])
        self.assertEqual(awake.do('own_name', 64), [12, b'Steam Player'.hex(), '????????'])
        two, three, four = 'é', 'バ', '\U0001F600'
        cases = [('', 64, ''), (None, 64, ''), ('x' * 500, 64, 'x' * 63), ('x' * 63, 64, 'x' * 63), ('abc', 1, ''), ('abc', 3, 'ab'),
                 (two * 40, 64, two * 31), (three * 40, 64, three * 21), (four * 40, 64, four * 15), ('ab' + four, 5, 'ab'), (four, 2, ''),
                 ('\x1b[31m\n{02}%s', 64, '\x1b[31m\n{02}%s')]
        for name, size, want in cases:
            with self.subTest(name=name and name[:8], size=size):
                awake.do('standin_name', name)
                data = want.encode()
                self.assertEqual(awake.do('own_name', size), [len(data), data.hex(), '????????'])
        self.check_clean(awake)
        self.assertEqual(awake.do('info')['state'], C['ILN_IDLE'], 'no route was opened for it')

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
        friend.wait('STATE', state=C['ILN_FINDING'], reason=C['ILN_LOST'], timeout=2)
        host.wait('PEER_IN', peer=peer, returned=1)
        self.assertEqual(friend.wait('PEER_IN', returned=1)['rights'], 6)
        self.check_clean(host, friend)

    def decoy(self, user: int, how: int) -> Peer:
        decoy = self.peer(user, speed=5)
        decoy.do('standin_decoy', stretched(PASSWORD)[0].hex(), how)
        return decoy

    def test_a_lobby_with_the_same_tag_does_not_hide_the_host(self):
        for name, how, fails in (('silent', SILENT, False), ('says no', DENIES, False), ('session fails', SILENT, True)):
            with self.subTest(decoy=name):
                self.section += '-'
                decoy = self.decoy(3, how)
                host, friend = self.peer(0, speed=5), self.peer(1, speed=5)
                host.host(route=STEAM)
                host.wait('STATE', state=C['ILN_HOSTING'])
                began = time.time()
                friend.connect(route=STEAM)
                if fails:
                    time.sleep(0.3)
                    friend.do('standin_fail', 1, 3)
                asks = host.wait('ASKS', timeout=6)
                self.assertGreater(asks['at'] - began, 4 / 5 if how == SILENT and not fails else 0)
                self.assertLess(asks['at'] - began, 0.7 if how == DENIES else 2.5)
                host.do('answer', asks['peer'], 1, 1)
                friend.wait('PEER_IN')
                self.assertEqual([e for e in friend.log if e['kind'] in ('ERROR', 'PEER_OUT')], [])
                self.assertEqual(friend.do('standin_sessions'), 1)
                self.check_clean(decoy, host, friend)
                Peer.close_all()

    def test_a_host_that_was_slow_gets_a_second_chance(self):
        host, friend = self.peer(0, speed=5), self.peer(1, speed=5)
        host.host(route=STEAM)
        host.wait('STATE', state=C['ILN_HOSTING'])
        host.order('stall', 1.6)
        friend.connect(route=STEAM)
        host.answer()
        host.wait('ASKS', timeout=4)
        self.check_clean(host, friend)

    def test_wrong_password_needs_every_lobby_to_say_so(self):
        for others, reason in (((DENIES,), 'ILN_WRONG_PASSWORD'), ((DENIES, SILENT), 'ILN_NOT_FOUND')):
            with self.subTest(others=others):
                self.section += '-'
                for i, how in enumerate(others):
                    self.decoy(2 + i, how)
                friend = self.peer(1, speed=20, tick=0.004)
                friend.connect(route=STEAM)
                friend.wait('ERROR', reason=C[reason])
                Peer.close_all()

    def test_failed_answers_of_steam_do_not_end_a_join(self):
        for call, how in ((510, 1), (510, 2), (510, 3), (504, 1), (504, 2), (504, 3)):
            with self.subTest(call=call, how=how):
                self.section += '-'
                host, friend = self.peer(0, speed=10, tick=0.004), self.peer(1, speed=10, tick=0.004)
                host.host(route=STEAM)
                host.wait('STATE', state=C['ILN_HOSTING'])
                friend.do('standin_spoil', call, how, 2)
                friend.connect(route=STEAM)
                host.wait('ASKS')
                self.check_clean(host, friend)
                Peer.close_all()

    def test_a_lobby_that_does_not_open_is_an_error(self):
        for how in (1, 2, 3):
            with self.subTest(how=how):
                self.section += '-'
                host = self.peer(0, speed=20, tick=0.004)
                host.do('standin_spoil', 513, how, 1)
                host.host(route=STEAM)
                host.wait('ERROR', reason=C['ILN_STEAM_FAILED'])
                host.wait('STATE', state=C['ILN_IDLE'])
                self.assertEqual(host.host(route=STEAM), 0)
                host.wait('STATE', state=C['ILN_HOSTING'])
                self.check_clean(host)
                Peer.close_all()

    def test_a_lost_lobby_opens_again_and_nobody_leaves(self):
        for told, broken in ((1, 0), (0, 0), (1, 1), (0, 3)):
            with self.subTest(told=told, broken=broken):
                self.section += '-'
                host, friend, late = (self.peer(i, speed=5) for i in range(3))
                host.host(route=STEAM)
                peer = join(host, friend, route=STEAM)
                host.do('standin_spoil', 513, broken, 1 if broken else 0)
                host.do('standin_lose_lobby', told)
                host.wait('STATE', state=C['ILN_OPENING'], timeout=3)
                self.assertEqual(friend.send(b'still here', peer=0), 0)
                host.wait('STATE', state=C['ILN_HOSTING'], timeout=8)
                self.assertEqual([e['data'] for e in host.messages()], [b'still here'])
                self.assertEqual(host.do('standin_lobbies'), 1 + (broken == 3))
                join(host, late, route=STEAM)
                host.do('standin_fail', 0, 1)
                host.wait('PEER_IN', peer=peer, returned=1)
                friend.wait('PEER_IN', returned=1)
                self.check_clean(host, friend, late)
                Peer.close_all()

    def test_sessions_of_strangers_close_again(self):
        host, stranger = self.peer(0, speed=10), self.peer(2)
        host.host(route=STEAM)
        host.wait('STATE', state=C['ILN_HOSTING'])
        stranger.do('standin_visit', 0)
        stranger.do('steam_send', FIRST_USER, 'knock')
        time.sleep(0.3)
        self.assertEqual((host.do('info')['packets_in'], host.do('standin_sessions')), (1, 1))
        time.sleep(1)
        self.assertEqual(host.do('standin_sessions'), 0)
        stranger.do('steam_send', FIRST_USER, 'knock')
        time.sleep(0.3)
        self.assertEqual(host.do('standin_sessions'), 1)
        host.do('close')
        self.assertEqual(host.do('standin_sessions'), 0)
        self.check_clean(host, stranger)

    def test_a_friend_is_no_stranger_after_ten_seconds(self):
        host, friend = self.peer(0, speed=10), self.peer(1, speed=10)
        host.host(route=STEAM)
        join(host, friend, route=STEAM)
        time.sleep(1.5)
        self.assertEqual(host.do('standin_sessions'), 1)
        self.assertEqual(friend.send(b'hello', peer=0), 0)
        host.wait('MESSAGE')
        self.assertEqual([e for e in host.log if e['kind'] == 'PEER_OUT'], [])

    def test_unloading_after_close_is_safe(self):
        for order in ('host', 'connect'):
            run = subprocess.run([sys.executable, '-B', '-c', UNLOAD, str(module_path()), str(standin_path()), self.section + order, order],
                                 capture_output=True, text=True, cwd=os.path.dirname(__file__), creationflags=subprocess.CREATE_NO_WINDOW)
            self.assertEqual((run.returncode, run.stdout.split()), (0, ['0', 'survived']), run.stderr)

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
            peer.do('own_name', 64)
            self.assertEqual(sorted(set(peer.do('looked_up'))), ALLOWED['steamExports'])
        lan.connect('127.0.0.1:9', route=LAN)
        self.assertEqual(lan.do('looked_up'), [])
        forbidden = re.compile(r'Init|RestartApp|RunCallbacks|Shutdown|Ticket|Subscribed|License|Dlc|ISteamUser|ISteamApps|GameServer|'
                               r'FriendPersona|FriendCount|SetPersona', re.I)
        self.assertEqual([n for n in ALLOWED['steamExports'] if 'ISteamFriends_' in n], ['SteamAPI_ISteamFriends_GetPersonaName'])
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
