"""Online between two co-op modules: host, connect, ask, accept, rights, kick, leave, and every way it can go wrong."""
from __future__ import annotations

import ctypes
import json
import re
import shutil
import struct
import tempfile
import time
import unittest
from pathlib import Path

import test_coop_store_blank_seat as stores
from coop_native_support import COOP, ROOT, SCHEMA as S, Bridge, built_dll, coop_build, fresh_dll, native_test
from coop_online_support import CODE, Game, coop_dll, flood, net_support

E, OP = S.enums['error'], S.enums['op']
PLAY, EXTRA = S.e('online_right', 'PLAY'), S.e('online_right', 'EXTRA')
MISSING = 'Online files are missing or from another version.'


class OnlineCase(unittest.TestCase):
    def setUp(self):
        self.port = net_support.free_port()
        self.addCleanup(Game.close_all)

    def game(self, **options) -> Game:
        return Game(self.port, **options)

    def open(self, **options) -> Game:
        host = self.game(**options)
        self.assertEqual(host.host(), 0)
        host.wait(lambda s: s['state'] == 'HOSTING')
        return host

    def join(self, host: Game, rights: int = PLAY, name: str = 'Party One', **options) -> tuple[Game, int]:
        friend = self.game(**options)
        self.assertEqual(friend.connect(self.port, name=name), 0)
        asks = host.wait(lambda s: s['asks_name'] == name)
        self.assertEqual(host.do('command', 'ANSWER', peer=asks['asks'], accept=1, rights=rights), 0)
        friend.wait(lambda s: s['state'] == 'JOINED')
        host.wait(lambda s: any(p['peer'] == asks['asks'] and p['present'] for p in s['peers']))
        return friend, asks['asks']


@native_test
class OnlineSessionTest(OnlineCase):
    def test_host_ask_accept_rights_kick(self):
        host = self.open()
        s = host.status()
        self.assertEqual((s['route'], s['reason'], s['text'], s['peers'], s['asks']), ('LAN', 'NONE', '', [], 0))
        friend = self.game()
        self.assertEqual(friend.connect(self.port), 0)
        asks = host.wait(lambda s: s['asks'])
        self.assertEqual((asks['asks_name'], asks['asks_count'], asks['peers']), ('Party One', 1, []))
        self.assertEqual(friend.wait(lambda s: s['state'] == 'ASKING')['peers'], [])
        self.assertEqual(host.do('command', 'ANSWER', peer=asks['asks'], accept=1), 0)
        inside = friend.wait(lambda s: s['state'] == 'JOINED' and s['peers'])
        self.assertEqual((inside['peers'][0]['name'], inside['rights'], inside['peers'][0]['present']), ('Player One', PLAY, 1),
                         'to play is always allowed')
        s = host.wait(lambda s: s['peers'])
        self.assertEqual((s['asks'], s['peers'][0]['name'], s['peers'][0]['rights'], s['text']), (0, 'Party One', PLAY, 'Party One joined.'))
        self.assertEqual(host.do('command', 'RIGHTS', peer=s['peers'][0]['peer'], rights=PLAY | EXTRA), 0)
        self.assertEqual(friend.wait(lambda s: s['rights'] != PLAY)['rights'], PLAY | EXTRA)
        self.assertEqual(host.wait(lambda s: s['peers'][0]['rights'] != PLAY)['peers'][0]['rights'], PLAY | EXTRA)
        self.assertEqual(host.do('command', 'KICK', peer=s['peers'][0]['peer']), 0)
        out = friend.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual((out['reason'], out['text'], out['peers'], out['rights']), ('KICKED', 'The host removed you.', [], 0))
        self.assertEqual(host.wait(lambda s: not s['peers'])['text'], 'Party One was removed.')
        self.assertEqual(host.status()['state'], 'HOSTING')

    def test_the_host_says_no(self):
        host, friend = self.open(), self.game()
        friend.connect(self.port)
        host.do('command', 'ANSWER', peer=host.wait(lambda s: s['asks'])['asks'], accept=0)
        self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF')['text'], 'The host said no.')
        s = host.wait(lambda s: not s['asks'])
        self.assertEqual((s['reason'], s['text'], s['asks_name']), ('REFUSED', 'Party One was not let in.', ''))

    def test_two_questions_come_one_after_the_other(self):
        host, a, b = (self.game(local=True) for _ in range(3))
        host.host(route='LOCAL')
        host.wait(lambda s: s['state'] == 'HOSTING')
        a.connect(route='LOCAL', name='Party One')
        first = host.wait(lambda s: s['asks'])
        b.connect(route='LOCAL', name='Party Two')
        s = host.wait(lambda s: s['asks_count'] == 2)
        self.assertEqual((s['asks'], s['asks_name']), (first['asks'], 'Party One'))
        host.do('command', 'ANSWER', peer=first['asks'], accept=1)
        s = host.wait(lambda s: s['asks_count'] == 1)
        self.assertEqual(s['asks_name'], 'Party Two')
        b.do('command', 'CLOSE')
        s = host.wait(lambda s: not s['asks'], 5)
        self.assertEqual((s['asks_name'], [p['name'] for p in s['peers']]), ('', ['Party One']))

    def test_leaving_on_either_side_is_told_to_the_other(self):
        host = self.open()
        friend, _ = self.join(host)
        self.assertEqual(friend.do('command', 'CLOSE'), 0)
        s = friend.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual((s['reason'], s['text']), ('NONE', ''))
        s = host.wait(lambda s: not s['peers'], 5)
        self.assertEqual((s['reason'], s['text']), ('LEFT', 'Party One left.'))
        friend, _ = self.join(host)
        self.assertEqual(host.do('command', 'CLOSE'), 0)
        self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF', 5)['text'], 'The host left.')
        self.assertEqual(host.wait(lambda s: s['state'] == 'OFF')['peers'], [])
        self.assertEqual(host.do('awake'), 0, 'back to one branch per frame')
        self.assertEqual(friend.do('awake'), 0)

    def test_shutting_down_tells_the_others_and_takes_no_time(self):
        host = self.open()
        friend, _ = self.join(host)
        self.assertLess(friend.do('shut_down'), 0.3)
        self.assertEqual(host.wait(lambda s: not s['peers'], 3)['text'], 'Party One left.')
        self.assertEqual(friend.connect(self.port), E['NOT_READY'], 'nothing starts after the shut-down')

    def test_turning_co_op_off_ends_online(self):
        host = self.open()
        friend, _ = self.join(host)
        host.do('ready', 0)
        self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF', 5)['text'], 'The host left.')
        s = host.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual((s['ready'], s['reason'], s['text']), (0, 'COOP_OFF', 'Online needs co-op to be on.'))
        self.assertEqual(host.host(), E['NOT_READY'])
        host.do('ready', 1)
        self.assertEqual(host.host(), 0)
        host.wait(lambda s: s['state'] == 'HOSTING' and s['reason'] == 'NONE')

    def test_a_wrong_code(self):
        self.open()
        friend = self.game(speed=6)
        self.assertEqual(friend.connect(self.port, password='blue-moon-7431'), 0)
        self.assertEqual(friend.wait(lambda s: s['state'] == 'FINDING')['peers'], [])
        s = friend.wait(lambda s: s['state'] == 'OFF', 10)
        self.assertEqual((s['reason'], s['text']), ('WRONG_PASSWORD', 'The code is wrong. Copy it from your friend again.'))

    def test_nobody_there(self):
        friend = self.game(speed=6)
        friend.connect(self.port)
        s = friend.wait(lambda s: s['state'] == 'OFF', 10)
        self.assertEqual((s['reason'], s['text']), ('NOT_FOUND', 'No game answered. Check that the host is open and the code is the same.'))

    def test_another_build_is_refused(self):
        host = self.open()
        stranger = net_support.Stranger(self.port, CODE)
        self.addCleanup(stranger.close)
        stranger.send(stranger.hello())
        stranger.send(stranger.proof(stranger.receive(), name=b'Old Friend', build=b'0.1.105-0123456789ab'))
        s = host.wait(lambda s: s['reason'] != 'NONE')
        self.assertEqual((s['state'], s['reason'], s['text'], s['asks']), ('HOSTING', 'VERSION', 'Old Friend has another version of the mod.', 0))

    def test_a_host_with_another_build(self):
        net_host = net_support.Peer(self.port)
        self.addCleanup(net_host.close)
        self.assertEqual(net_host.host(password=CODE, build='0.1.105-0123456789ab'), 0)
        friend = self.game()
        friend.connect(self.port)
        s = friend.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual((s['reason'], s['text']), ('VERSION', 'You and the host have different versions of the mod.'))

    def test_own_names(self):
        host = self.game(steam=None)
        host.host()
        host.wait(lambda s: s['state'] == 'HOSTING')
        cases = [(None, 'Player'), ('', 'Player'), ('Rikku', 'Rikku'), ('  Rikku  ', 'Rikku'), ('x' * 400, 'x' * 24),
                 ('\U0001f600' * 9 + 'Rikku', '?????????Rikku'),
                 ('\U0001f600' * 23 + 'abc', '?' * 23 + 'a'), ('Ren\xe9e', 'Renee'), ('\u30d0\u30eb', 'Player'), ('\x1b[31m\n{02}%s', '?[31m??02??s')]
        for steam, shown in cases:
            with self.subTest(steam=steam and steam[:20]):
                friend = self.game(steam=steam)
                self.assertEqual(friend.do('open', 'CONNECT', 'LAN', CODE), 0)
                asks = host.wait(lambda s: s['asks'])
                self.assertEqual(asks['asks_name'], shown)
                if steam:
                    self.assertNotIn(steam[:5], friend.do('log'))
                host.do('command', 'ANSWER', peer=asks['asks'], accept=1)
                friend.wait(lambda s: s['peers'] and s['peers'][0]['name'] == 'Player')
                friend.do('command', 'CLOSE')
                host.wait(lambda s: not s['peers'])
                friend.close()

    def test_accents_go_and_the_letters_stay(self):
        dll = ctypes.WinDLL(str(coop_dll()))
        cases = {'Ren\xe9': 'Rene', 'Rene\u0301': 'Rene', 'Zo\xeb \xc5ngstr\xf6m': 'Zoe Angstrom', 'Stra\xdfe': 'Strasse', '\xc6sir': 'AEsir',
                 'c\u0153ur': 'coeur', '\u0141\xf3d\u017a': 'Lodz', '\u011e\xfcl\u015fah \u0130\u0131': 'Gulsah Ii', '\u0218tefan \u021b': 'Stefan t',
                 'Nguy\u1ec5n': 'Nguyen', '\xde\xf3r': 'Thor', 'x' * 23 + '\xdf': 'x' * 23 + 's', '\xd7a\xf7': '?a?', 'a\u20acb': 'a?b',
                 '\u0416\u043e': 'Player', '\U0001f600a': '?a'}
        out = ctypes.create_string_buffer(25)
        for name, shown in cases.items():
            raw = name.encode('utf-8')
            dll.ILCT_OnlineCleanName(raw, len(raw) + 1, out)
            self.assertEqual(out.value.decode(), shown, ascii(name))
        for raw, shown in {b'a\xc3': b'a?', b'a\xe1\xbb': b'a?', b'\xc3(a': b'?(a', b'\xc0\xafa': b'?a', b'\xf0\x9f\x98': b'Player'}.items():
            dll.ILCT_OnlineCleanName(raw, len(raw), out)
            self.assertEqual(out.value, shown, raw)

    def test_a_question_is_told_in_the_battle_log(self):
        host, friend = self.open(), self.game()
        name = 'Party One of Twenty-Four'
        lines = [f'{name} wants to join', 'Answer in the Mod Menu, Co-op, Online']
        self.assertEqual(host.do('log_lines', 1000), [])
        friend.connect(self.port, name=name)
        peer = host.wait(lambda s: s['asks'])['asks']
        self.assertEqual(host.do('log_lines', 2000, 0), [], 'not while a menu or a load hides the log')
        self.assertEqual(host.do('log_lines', 2010, 1, 0), [], 'nor while it is switched off')
        self.assertEqual(host.do('log_lines', 5000), lines)
        self.assertEqual(host.do('log_lines', 34990), lines)
        self.assertEqual(host.do('log_lines', 35000), lines * 2, 'once more after 30 s')
        self.assertEqual(host.do('log_lines', 95000), lines * 2)
        host.do('command', 'ANSWER', peer=peer, accept=0)
        host.wait(lambda s: not s['asks'])
        self.assertEqual(host.do('log_lines', 96000), lines * 2)
        self.assertNotIn('Party One', host.do('log'))

    def test_the_way_back_in_until_the_host_answers(self):
        host, second = self.open(), self.game()
        friend, _ = self.join(host, speed=20)
        host.kill()
        friend.wait(lambda s: s['returning'] and s['state'] == 'FINDING')
        self.assertEqual(second.host(), 0)
        s = friend.wait(lambda s: s['state'] == 'ASKING')
        self.assertEqual((s['returning'], s['text']), (1, 'Waiting for the host to let you in.'))
        second.do('command', 'ANSWER', peer=second.wait(lambda s: s['asks'])['asks'], accept=1)
        s = friend.wait(lambda s: s['state'] == 'JOINED')
        self.assertEqual((s['returning'], s['text']), (0, ''))

    def test_the_lobby_is_lost_while_hosting(self):
        host = self.game()
        host.host(route='STEAM')
        first = [host.wait(lambda s: s['state'] == 'OPENING')['text'], host.wait(lambda s: s['state'] == 'HOSTING')['text']]
        self.assertEqual(first, ['', ''])
        self.assertEqual(host.do('lose_lobby')[-2:], [['OPENING', 'The way in for new friends is being opened again.'], ['HOSTING', '']])

    def test_the_ui_tick_takes_over_after_100_ms(self):
        self.assertEqual(self.open().do('two_hooks'), [0, 2, 0])

    def test_the_steam_route(self):
        section = f'coop-online-{time.time_ns()}'
        host = self.game(steam='Rikku', section=section, user=0)
        friend = self.game(steam='Paine', section=section, user=1)
        self.assertEqual(host.host(route='STEAM'), 0)
        host.wait(lambda s: s['state'] == 'HOSTING' and s['route'] == 'STEAM')
        friend.do('open', 'CONNECT', 'STEAM', CODE)
        asks = host.wait(lambda s: s['asks'])
        self.assertEqual(asks['asks_name'], 'Paine')
        host.do('command', 'ANSWER', peer=asks['asks'], accept=1)
        self.assertEqual(friend.wait(lambda s: s['peers'])['peers'][0]['name'], 'Rikku')
        host.do('command', 'CLOSE')
        self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF')['text'], 'The host left.')

    def test_steam_is_not_running(self):
        game = self.game(steam=None)
        self.assertEqual(game.host(route='STEAM'), 0)
        s = game.wait(lambda s: s['reason'] != 'NONE')
        self.assertEqual((s['state'], s['reason'], s['text']), ('OFF', 'NO_STEAM', 'Steam is not running.'))

    def test_a_killed_friend_goes_silent_and_then_loses_the_place(self):
        host = self.open(speed=20)
        friend, _ = self.join(host)
        friend.kill()
        s = host.wait(lambda s: s['peers'] and not s['peers'][0]['present'], 10)
        self.assertEqual((s['reason'], s['text']), ('LOST', 'Party One lost the connection.'))
        self.assertEqual(host.wait(lambda s: not s['peers'], 10)['text'], 'Party One did not come back.')

    def test_a_killed_host_is_waited_for_and_then_given_up(self):
        host = self.open()
        friend, _ = self.join(host, speed=20)
        self.assertGreaterEqual(friend.status()['peers'][0]['silent_ms'], 0)
        host.kill()
        s = friend.wait(lambda s: s['returning'], 10)
        self.assertEqual((s['state'], s['text']), ('FINDING', 'The connection was lost. Trying to get back in.'))
        s = friend.wait(lambda s: s['state'] == 'OFF', 10)
        self.assertEqual((s['reason'], s['text'], s['returning']), ('LOST', 'The connection was lost.', 0))

    def test_twelve_seconds_without_a_tick(self):
        host = self.open()
        friend, peer = self.join(host)
        host.order('stall', 12)
        time.sleep(11)
        self.assertEqual(friend.status()['state'], 'JOINED')
        host.answer()
        friend.do('stall', 12)
        time.sleep(1)
        self.assertEqual((friend.status()['state'], host.status()['peers'][0]['present']), ('JOINED', 1))
        self.assertEqual(host.do('command', 'RIGHTS', peer=peer, rights=PLAY | EXTRA), 0)
        friend.wait(lambda s: s['rights'] == PLAY | EXTRA)

    def test_names_from_other_computers_are_made_harmless(self):
        host = self.open()
        cases = {b'\x1b[31m{02}%s\\n<b>\x01\x7f': '?[31m?02??s?n?b???', b'\xe3\x83\x90\xe3\x83\xab': 'Player',
                 b'A' * 63: 'A' * 24, b'   ': 'Player', b'  Ren\xc3\xa9e  ': 'Renee', b'\xff\xfe': 'Player'}
        for i, (raw, shown) in enumerate(cases.items()):
            with self.subTest(raw=raw):
                stranger = net_support.Stranger(self.port, CODE)
                stranger.send(stranger.hello())
                stranger.send(stranger.proof(stranger.receive(), name=raw, build=self.build_id().encode()))
                s = host.wait(lambda s: s['asks'])
                self.assertEqual(s['asks_name'], shown)
                host.do('command', 'ANSWER', peer=s['asks'], accept=1)
                s = host.wait(lambda s: s['peers'])
                self.assertEqual((s['peers'][0]['name'], s['text']), (shown, f'{shown} joined.'))
                host.do('command', 'KICK', peer=s['peers'][0]['peer'])
                host.wait(lambda s: not s['peers'])
                stranger.close()
                # A kicked address stays out for this session.
                host.do('command', 'CLOSE')
                host.wait(lambda s: s['state'] == 'OFF')
                host.host()
                host.wait(lambda s: s['state'] == 'HOSTING')

    @staticmethod
    def build_id() -> str:
        d = ctypes.WinDLL(str(coop_dll()))
        d.ILCT_OnlineBuildId.restype = ctypes.c_char_p
        return d.ILCT_OnlineBuildId().decode()


@native_test
class OnlineRequestTest(OnlineCase):
    def test_the_network_dll_is_missing(self):
        game = self.game(net=None)
        self.assertEqual(game.host(), 0)
        s = game.wait(lambda s: s['reason'] != 'NONE')
        self.assertEqual((s['state'], s['reason'], s['text'], game.do('awake')), ('OFF', 'MISSING', MISSING, 0))

    def test_the_network_dll_has_another_abi(self):
        game = self.game(net='other')
        self.assertEqual(game.connect(self.port), 0)
        self.assertEqual(game.wait(lambda s: s['reason'] != 'NONE')['text'], MISSING)

    def test_hosts_and_friends_that_cannot_start(self):
        game, nowhere = self.game(), self.game(in_a_world=0)
        cases = [(game, 'CONNECT', {'route': 'LOCAL'}, 'LOCAL_OFF', 'This way to join is only for tests.'),
                 (game, 'COPY_CODE', {'route': 'NONE'}, 'NOT_HOSTING', 'Host a game first.'),
                 (nowhere, 'CONNECT', {}, 'NO_WORLD', 'Load one of your saves first, then connect. You come back to it when you leave.')]
        for who, action, how, reason, text in cases:
            with self.subTest(reason=reason):
                before = who.status()['notice']
                self.assertEqual(who.do('command', action, **{'route': 'LAN', **how}), 0)
                s = who.wait(lambda s: s['notice'] > before)
                self.assertEqual((s['state'], s['reason'], s['text']), ('OFF', reason, text))

    def test_ready_and_the_loaded_save_as_the_module_sees_them(self):
        host = self.open()
        game = self.game(ready=-1, in_a_world=-1)
        self.assertEqual((game.host(), game.status()['ready']), (E['NOT_READY'], 0), 'nothing is patched')
        game.do('call', 'ILCT_PatchSetArmed', 1)
        self.assertEqual(game.status()['ready'], 1)
        self.assertEqual(game.connect(self.port), 0)
        self.assertEqual(game.wait(lambda s: s['reason'] != 'NONE')['reason'], 'NO_WORLD', 'no session yet')
        game.do('call', 'ILCT_SesStart', 0, 0)
        phases = {1: 'OFF', 2: 'FINDING', 4: 'FINDING', 5: 'FINDING'}
        for phase, state in phases.items():
            with self.subTest(phase=phase):
                game.do('phase', phase)
                before = game.status()['notice']
                self.assertEqual(game.connect(self.port), 0)
                s = game.wait(lambda s: s['state'] != 'OFF' or s['notice'] > before)
                self.assertEqual((s['state'] != 'OFF', s['reason']), (state != 'OFF', 'NONE' if state != 'OFF' else 'NO_WORLD'))
                game.do('command', 'CLOSE')
                game.wait(lambda s: s['state'] == 'OFF')
        host.do('command', 'CLOSE')
        host.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual(game.host(), 0, 'a host has a save loaded')
        game.wait(lambda s: s['state'] == 'HOSTING')
        game.do('call', 'ILCT_CtlReset')
        game.do('call', 'ILCT_CtlKill', 1)
        game.do('call', 'ILCT_CtlStep', 0)
        self.assertEqual(game.wait(lambda s: s['state'] == 'OFF')['reason'], 'COOP_OFF')
        self.assertEqual(game.host(), E['NOT_READY'])

    def test_requests_that_do_not_fit_the_moment(self):
        host = self.open()
        host.host()
        self.assertEqual(host.wait(lambda s: s['reason'] != 'NONE')['text'], 'Leave the current session first.')
        self.assertEqual(host.status()['state'], 'HOSTING')
        for action in ('ANSWER', 'RIGHTS', 'KICK'):
            before = host.status()['notice']
            self.assertEqual(host.do('command', action, peer=77), 0)
            self.assertEqual(host.wait(lambda s: s['notice'] > before)['text'], 'That player is no longer there.')

    def test_records_that_break_the_format(self):
        bridge = Bridge(fresh_dll())
        host, close = {'action': 1, 'route': 1}, {'action': 3, 'route': 0}
        bad = [{**host, 'action': 0}, {**host, 'action': 8}, {**host, 'route': 4}, {**host, 'route': 0}, {**host, 'accept': 2},
               {**host, 'accept': 1}, {**host, 'rights': 1}, {**host, 'rights': 4}, {**host, 'peer': 1}, {**close, 'route': 1},
               {**close, 'peer': 1}, {**close, 'action': 4}, {**close, 'action': 7, 'peer': 1}]
        for fields in bad:
            with self.subTest(**{k: str(v) for k, v in fields.items()}):
                self.assertEqual(self.send(bridge, fields), E['BAD_FIELD'])
        for fields in (host, close, {**close, 'action': 4, 'peer': 1, 'accept': 1, 'rights': 3}, {**close, 'action': 7}):
            self.assertEqual(self.send(bridge, fields), E['NOT_READY'], 'well formed')

    def send(self, bridge: Bridge, fields: dict) -> int:
        record = {'header': S.header('ONLINE_COMMAND', S.size('ilc_online_command')), **fields}
        return bridge.call(OP['ONLINE_COMMAND'], bytes(S.encode('ilc_online_command', record)))[0]

    def test_the_local_route_needs_the_test_setting(self):
        host, friend = self.game(local=True), self.game(local=True)
        self.assertEqual(host.host(route='LOCAL'), 0)
        host.wait(lambda s: s['state'] == 'HOSTING' and s['route'] == 'LOCAL')
        self.assertEqual(friend.connect(route='LOCAL'), 0)
        host.do('command', 'ANSWER', peer=host.wait(lambda s: s['asks'])['asks'], accept=1, rights=PLAY | EXTRA)
        self.assertEqual(friend.wait(lambda s: s['state'] == 'JOINED')['rights'], PLAY | EXTRA)

    def test_the_code_is_forgotten(self):
        host, friend = self.open(), self.game()
        friend.connect(self.port)
        host.wait(lambda s: s['asks'])
        for game in (host, friend):
            self.assertFalse(game.do('module_data_holds', CODE))
            log = game.do('log')
            self.assertNotIn(CODE, log)
            self.assertNotIn('Party One', log)
            self.assertIn('online:', log)
            self.assertNotIn(CODE, str(game.status()))
        self.assertTrue(host.do('module_data_holds', 'Party One'), 'the search itself works')
        off = self.game(ready=0)
        self.assertEqual(off.host(), E['NOT_READY'])
        self.assertFalse(off.do('module_data_holds', CODE))


CODE_SHAPE = r'ILC(-[0-9A-HJKMNP-TV-Z]{5}){4}'


@native_test
class PartyCodeTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))

    def new(self) -> str:
        out = ctypes.create_string_buffer(28)
        self.assertEqual(self.dll.ILCT_OnlineNewCode(out), 1)
        return out.value.decode()

    def read(self, text: str) -> str | None:
        out = ctypes.create_string_buffer(28)
        return out.value.decode() if self.dll.ILCT_OnlineReadCode(ctypes.c_wchar_p(text), len(text), out) else None

    def test_new_codes(self):
        codes = [self.new() for _ in range(2000)]
        self.assertEqual(len(set(codes)), 2000)
        for code in codes[:50]:
            self.assertRegex(code, f'^{CODE_SHAPE}$')
            self.assertEqual(self.read(code), code)
        letters = ''.join(c[3:].replace('-', '') for c in codes)
        for letter in '0123456789ABCDEFGHJKMNPQRSTVWXYZ':
            self.assertTrue(1050 < letters.count(letter) < 1450, f'{letter}: {letters.count(letter)} of 1250 expected')

    def test_what_counts_as_a_code(self):
        code = 'ILC-7K3QX-01ABC-ZZZZZ-9Y8WV'
        plain = code.replace('-', '')
        for text in (code, code.lower(), plain, plain.lower(), f'  \t{code}\r\n', f'\u200b{code}\xa0', 'ilc-7k3qx-OiABC-zzzzz-9y8wv',
                     'ilc-7k3qx-olabc-zzzzz-9y8wv'):
            self.assertEqual(self.read(text), code, repr(text))
        for text in ('', '   ', 'ILC', 'ILC-', code[:-1], code + '1', plain[3:], code.replace('Z', 'U'), 'my code: ' + code, code + ' thanks',
                     code.replace('-', ' '), code.replace('7', '\uff17'), code.replace('Z', '\u017d'), 'ILC' + '-' * 5000 + plain[3:],
                     'https://example.com', 'XLC' + code[3:], code + code):
            self.assertIsNone(self.read(text), repr(text[:60]))


@native_test
class ClipboardTest(OnlineCase):
    def hosting(self) -> tuple[Game, str]:
        host = self.game()
        self.assertEqual(host.do('command', 'HOST', route='LAN'), 0)
        s = host.wait(lambda s: s['text'] and s['state'] == 'HOSTING')
        self.assertEqual((s['reason'], s['text']), ('NONE', 'The party code is copied. Paste it to your friend.'))
        return host, host.do('read')

    def test_the_code_goes_from_one_clipboard_to_the_other(self):
        host, code = self.hosting()
        self.assertRegex(code, f'^{CODE_SHAPE}$')
        friend = self.game()
        friend.do('write', f'  {code.lower().replace("-", "")}\r\n')
        self.assertEqual(friend.do('command', 'CONNECT', route='LAN'), 0)
        asks = host.wait(lambda s: s['asks'])
        self.assertEqual(asks['asks_name'], 'Player One')
        host.do('command', 'ANSWER', peer=asks['asks'], accept=1)
        friend.wait(lambda s: s['state'] == 'JOINED')
        for game in (host, friend):
            log = game.do('log')
            self.assertIn('online:', log)
            for form in (code, code.replace('-', ''), code[4:9]):
                self.assertNotIn(form, str(game.status()))
                self.assertNotIn(form.lower(), log.lower())
        self.assertFalse(friend.do('module_data_holds', code), 'the friend needs it no longer')
        self.assertTrue(host.do('module_data_holds', code), 'the host can copy it again')
        host.do('write', 'something else')
        self.assertEqual(host.do('command', 'COPY_CODE'), 0)
        before = host.status()['notice']
        host.wait(lambda s: s['notice'] > before or s['text'].startswith('The party code'))
        self.assertEqual(host.do('read'), code)
        host.do('command', 'CLOSE')
        host.wait(lambda s: s['state'] == 'OFF')
        self.assertFalse(host.do('module_data_holds', code), 'wiped on close')
        self.assertEqual(friend.wait(lambda s: s['state'] == 'OFF')['text'], 'The host left.')

    def test_every_session_has_its_own_code(self):
        host, first = self.hosting()
        host.do('command', 'CLOSE')
        host.wait(lambda s: s['state'] == 'OFF' and not host.do('awake'))
        host.do('command', 'HOST', route='LAN')
        host.wait(lambda s: s['text'].startswith('The party code'))
        self.assertNotEqual(host.do('read'), first)

    def test_a_clipboard_without_a_code(self):
        friend = self.game()
        secret = 'my bank password 4711'
        for text in (secret, '', None, 'ILC-12345', 'x' * 200_000):
            with self.subTest(text=str(text)[:30]):
                friend.do('write', text)
                before = friend.status()['notice']
                self.assertEqual(friend.do('command', 'CONNECT', route='LAN'), 0)
                s = friend.wait(lambda s: s['notice'] > before)
                self.assertEqual((s['state'], s['reason'], s['route'], s['text']), ('OFF', 'NO_CODE', 'NONE', "Copy your friend's party code first."))
        self.assertFalse(friend.do('module_data_holds', secret))
        self.assertNotIn(secret, friend.do('log'))
        self.assertEqual(friend.do('awake'), 0)

    def test_a_clipboard_another_program_holds(self):
        host = self.game()
        host.do('hold', 1.6)
        began = time.monotonic()
        host.do('command', 'HOST', route='LAN')
        s = host.wait(lambda s: s['text'])
        self.assertEqual((s['state'], s['reason'], s['text']),
                         ('HOSTING', 'CLIPBOARD_HELD', 'Another program is using the clipboard. Press Copy the code again.'))
        self.assertGreater(time.monotonic() - began, 0.9)
        self.assertLess(host.do('worst_tick'), 0.5, 'no frame waits for the clipboard')
        time.sleep(1)
        host.do('command', 'COPY_CODE')
        host.wait(lambda s: s['text'].startswith('The party code'))
        self.assertRegex(host.do('read'), CODE_SHAPE)
        friend = self.game()
        friend.do('hold', 1.6)
        friend.do('command', 'CONNECT', route='LAN')
        self.assertEqual(friend.wait(lambda s: s['state'] != 'OFF')['state'], 'FINDING')
        s = friend.wait(lambda s: s['state'] == 'OFF')
        self.assertEqual(s['text'], 'Another program is using the clipboard. Try again.')

    def test_the_code_stays_out_of_clipboard_histories(self):
        host, _ = self.hosting()
        self.assertEqual(host.do('private_marks'), {'ExcludeClipboardContentFromMonitorProcessing': 0, 'CanIncludeInClipboardHistory': 0,
                                                    'CanUploadToCloudClipboard': 0})
        host.do('write', 'something else')
        self.assertEqual(set(host.do('private_marks').values()), {None})

    def test_a_program_that_never_hands_its_text_over(self):
        host, code = self.hosting()
        host.do('command', 'CLOSE')
        host.wait(lambda s: s['state'] == 'OFF')
        friend = self.game()
        friend.do('promise', 5, code)
        began = time.monotonic()
        friend.do('command', 'CONNECT', route='LAN')
        self.assertEqual(friend.wait(lambda s: s['state'] != 'OFF')['state'], 'FINDING')
        friend.do('command', 'HOST', route='LAN')
        s = friend.wait(lambda s: s['text'])
        self.assertEqual((s['state'], s['text']), ('FINDING', 'Leave the current session first.'))
        s = friend.wait(lambda s: s['state'] == 'OFF', 4)
        self.assertEqual((s['reason'], s['text']), ('CLIPBOARD_HELD', 'Another program is using the clipboard. Try again.'))
        self.assertTrue(1.9 < time.monotonic() - began < 2.8, time.monotonic() - began)
        before = s['notice']
        self.assertEqual(friend.do('command', 'HOST', route='LAN'), 0, 'while the clipboard thread is still waiting')
        s = friend.wait(lambda s: s['notice'] > before, 4)
        self.assertEqual((s['state'], s['reason'], s['text']),
                         ('HOSTING', 'CLIPBOARD_HELD', 'Another program is using the clipboard. Press Copy the code again.'))
        friend.do('command', 'CLOSE')
        friend.wait(lambda s: s['state'] == 'OFF')
        time.sleep(max(0, 5.6 - (time.monotonic() - began)))
        s = friend.status()
        self.assertEqual((s['state'], s['text'], friend.do('awake'), friend.do('module_data_holds', code)), ('OFF', '', 0, False), 'the late text is dropped')
        self.assertLess(friend.do('worst_tick'), 0.5)
        friend.do('write', code)
        friend.do('command', 'CONNECT', route='LAN')
        friend.wait(lambda s: s['state'] == 'FINDING' and not s['text'])

    def test_a_second_request_during_a_copy(self):
        host = self.game()
        host.do('hold', 0.5)
        host.do('command', 'HOST', route='LAN')
        host.do('command', 'HOST', route='LAN')
        self.assertEqual(host.wait(lambda s: s['text'])['text'], 'Leave the current session first.')
        host.do('command', 'CONNECT', route='LAN')
        self.assertEqual(host.wait(lambda s: s['text'].startswith('The party code'))['state'], 'HOSTING')
        self.assertRegex(host.do('read'), CODE_SHAPE)

    def test_giving_up_while_the_clipboard_is_held(self):
        host, code = self.hosting()
        friend = self.game()
        friend.do('write', code)
        friend.do('hold', 0.5)
        friend.do('command', 'CONNECT', route='LAN')
        friend.wait(lambda s: s['state'] == 'FINDING')
        friend.do('command', 'CLOSE')
        friend.wait(lambda s: s['state'] == 'OFF')
        time.sleep(1.2)
        self.assertEqual((friend.status()['state'], friend.do('awake'), friend.do('module_data_holds', code)), ('OFF', 0, False))
        self.assertEqual(host.status()['asks'], 0)

    def test_the_names_of_the_player_and_the_pc_are_never_read(self):
        text = ''.join(p.read_text(encoding='utf-8') for p in (COOP / 'src/online').glob('*.*'))
        for name in ('GetUserName', 'GetComputerName', 'USERNAME', 'COMPUTERNAME', 'GetPersonaName', 'gethostname'):
            self.assertNotIn(name, text)


@native_test
class OnlineStuckTest(unittest.TestCase):
    def test_a_step_that_never_returns_does_not_hold_up_the_exit(self):
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            dll = ctypes.WinDLL(shutil.copy(coop_dll(), Path(tmp) / 'stuck.dll'))
        dll.ILCT_OnlineHold()
        began = time.monotonic()
        dll.ILCT_OnlineShutDown()
        self.assertLess(time.monotonic() - began, 0.6)
        self.assertEqual(dll.ILCT_OnlineAwake(), 0)


@native_test
class OnlineCostTest(OnlineCase):
    def test_a_friend_who_floods_the_host(self):
        gone = 'Party One was removed: that game sent something wrong.'
        walks = struct.pack('<BHBI6f', 10, 29, 1, 1, *[1.0] * 6)  # one record of the kind STEER
        for messages, pause, what, ends in ((40, 0.016, walks, {'Party One joined.'}), (20, 0, walks, {'Party One joined.', gone}), (200, 0, walks, {gone}),
                                            (1, 0, b'x' * 1000, {gone}), (1, 0, walks + walks, {gone})):
            with self.subTest(messages=messages, size=len(what)):
                self.port = net_support.free_port()
                host = self.open()
                sender = flood(self.port, OnlineSessionTest.build_id(), 6, messages, pause, what)
                used = host.do('frames', 5)
                sender.wait(10)
                print(f'\nA friend who sends {messages} x {len(what)} bytes at a time, ms per frame: {used}')
                self.assertEqual((used['polls'], used['state'], used['inside']), (1, 'HOSTING', used['text'] != gone))
                self.assertIn(used['text'], ends)
                self.assertGreater(used['frames'], 100)
                self.assertLess(used['p95'], 1.5)

    def test_what_a_frame_pays(self):
        host = self.open()
        self.join(host)
        idle = sorted(self.game(net=None).do('bench', 1_000_000) for _ in range(3))[1]
        used = sorted(host.do('bench', 2000) for _ in range(5))[2]
        print(f'\nOnline, per main loop pass: unused {idle:.2f} ns, hosting one friend {used / 1000:.2f} us')
        self.assertLess(idle, 50)
        self.assertLess(used, 100_000)


@native_test
class OnlineIdleTest(unittest.TestCase):
    def test_unused_means_asleep(self):
        d = ctypes.WinDLL(str(coop_dll()))
        before = d.ILCT_OnlineSteps()
        for _ in range(100):
            d.ILCT_FocusCall(1, (ctypes.c_ubyte * 0x100)(), 1)
        self.assertEqual((d.ILCT_OnlineAwake(), d.ILCT_OnlineSteps() - before), (0, 0))

    def test_the_shipped_dll_says_not_ready_and_knows_no_network_dll(self):
        bridge = Bridge(fresh_dll())
        record = {'header': S.header('ONLINE_COMMAND', S.size('ilc_online_command')), 'action': 3}
        self.assertEqual(bridge.call(OP['ONLINE_COMMAND'], bytes(S.encode('ilc_online_command', record)))[0], E['NOT_READY'])
        code, out = bridge.call(OP['GET_ONLINE'])
        self.assertEqual(code, S.size('ilc_online'))
        s = S.decode('ilc_online', out)
        self.assertEqual((s['state'], s['ready'], s['reason']), (0, 0, S.e('online_reason', 'COOP_OFF')))

    def test_the_build_id_names_the_mod_version_and_the_source(self):
        version = re.search(r'badge/version-([\d.]+)-', (ROOT / 'README.md').read_text(encoding='utf-8')).group(1)
        header = (COOP / 'include/ilc/version.h').read_text(encoding='utf-8')
        self.assertEqual(re.search(r'ILC_MOD_VERSION "([^"]+)"', header).group(1), version, 'version.h and the README badge move together')
        source = coop_build.source_id(coop_build.source_files())
        self.assertIn(f'{version}-{source[:12]}\0'.encode(), built_dll().read_bytes())

    def test_only_the_handle_lookup_reaches_for_the_network_dll(self):
        text = ''.join(p.read_text(encoding='utf-8') for p in (COOP / 'src/online').glob('*.*'))
        self.assertIn('GetModuleHandleW(L"ivalice-legacy-net.dll")', text)
        self.assertNotIn('LoadLibrary', text)

    def test_the_line_is_kept_from_both_hooks_and_from_a_stalled_co_op_thread(self):
        focus = (COOP / 'src/focus/focus.cpp').read_text(encoding='utf-8')
        tick = (COOP / 'src/runtime/tick.cpp').read_text(encoding='utf-8')
        self.assertEqual(focus.count('online::step(online::MAIN_LOOP)'), 1)
        self.assertEqual(tick.count('online::step(online::UI_TICK)'), 2, 'the tick and its stale handler')
        boot = (COOP / 'src/boot/boot.cpp').read_text(encoding='utf-8')
        self.assertIn('online::shut_down()', boot[boot.index('void on_cleanup()'):])


@unittest.skipIf(stores.LuaRuntime is None, 'requires lupa')
class LocalRouteSettingTest(unittest.TestCase):
    def asked(self, diagnostics) -> tuple[int, bool]:
        """network_mode of the record for a coop.json with these diagnostics, and whether the store keeps the setting."""
        with tempfile.TemporaryDirectory() as tmp:
            file = Path(tmp) / stores.PATH
            file.parent.mkdir(parents=True)
            file.write_text(json.dumps({'schema': 2, 'diagnostics': diagnostics}), encoding='utf-8')
            _, store = stores.BlankSeatTest.store(self, Path(tmp))
            store.load()
            record = store.to_record(store.state, 1)
            return record.network_mode, store.state.diagnostics.localRoute

    def test_off_unless_the_file_asks_and_on_no_page(self):
        self.assertEqual(self.asked({}), (0, False))
        self.assertEqual(self.asked({'localRoute': True}), (1, True))
        self.assertEqual(self.asked({'localRoute': 'yes'}), (0, False))
        page = (ROOT / 'package/x64/scripts/IvaliceLegacy/coop/page.lua').read_text(encoding='utf-8')
        self.assertNotIn('localRoute', page)


if __name__ == '__main__':
    unittest.main()
