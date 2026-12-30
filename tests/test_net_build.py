from __future__ import annotations

import ctypes
import hashlib
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import net_api
from net_api import C, NET, Event, Net, PeerStatus, Status
from net_support import CAN_BUILD, COMPILER, LAN, LOCAL, STEAM, free_port, module_path, net_build
from test_coop_public_hygiene import hits

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class BuildTest(unittest.TestCase):
    def test_two_builds_are_identical_and_match_the_record(self):
        digests = []
        for _ in range(2):
            with tempfile.TemporaryDirectory(prefix='iln-repro-') as temp:
                manifest = net_build.build(COMPILER, Path(temp))
                self.assertTrue(manifest['audit']['ok'])
                digests.append(manifest['dllSha256'])
        self.assertEqual(digests[0], digests[1])
        self.assertEqual(json.loads((NET / 'golden.json').read_text(encoding='utf-8'))['dllSha256'], digests[0])
        self.assertEqual(hashlib.sha256(module_path().read_bytes()).hexdigest(), digests[0])

    def test_the_audit_sees_what_it_must_refuse(self):
        data = module_path().read_bytes()
        self.assertTrue(net_build.audit(data)['ok'])
        for old, new in ((b'SteamAPI_ISteamMatchmaking_LeaveLobby\0', b'SteamAPI_ISteamUser_GetAuthTicketXYZ\0\0'),
                         (b'SteamAPI_RegisterCallResult\0', b'SteamAPI_RunCallbacks\0\0\0\0\0\0\0'), (b'recvfrom\0', b'connect\0\0'),
                         (b'GetProcAddress\0', b'LoadLibraryA\0\0\0')):
            self.assertEqual(len(old), len(new))
            self.assertIn(old, data)
            self.assertFalse(net_build.audit(data.replace(old, new))['ok'], new)

    def test_the_header_is_plain_c_and_the_records_match(self):
        with tempfile.TemporaryDirectory(prefix='iln-header-') as temp:
            source = Path(temp) / 'header.c'
            sizes = {'iln_event': Event, 'iln_peer_status': PeerStatus, 'iln_status_info': Status}
            source.write_text('#include "iln.h"\n' + ''.join(f'_Static_assert(sizeof({name}) == {ctypes.sizeof(record)}, "");\n'
                                                            for name, record in sizes.items()), encoding='utf-8')
            subprocess.run([str(COMPILER.with_name('gcc.exe')), '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsyntax-only', f'-I{NET / "include"}',
                            str(source)], check=True, env=net_build.pin.tool_environment(COMPILER))

    def test_no_planning_words_or_long_comments(self):
        files = [p for p in NET.rglob('*') if p.is_file() and not {'build', '__pycache__'} & set(p.relative_to(NET).parts)]
        files += (ROOT / 'tests').glob('*net_*.py')
        self.assertGreater(len(files), 18)
        for path in files:
            text = path.read_text(encoding='utf-8')
            self.assertEqual(hits(text), [], path.name)
            run = 0
            for line in text.splitlines():
                run = run + 1 if line.strip().startswith('//') else 0
                self.assertLessEqual(run, 2, f'{path.name}: {line}')
                self.assertLessEqual(len(line), 160, f'{path.name}: {line}')


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class QuietTest(unittest.TestCase):
    """The module does nothing before host or connect, and nothing is left after close."""
    WATCHED = ('WSAStartup', 'socket', 'bind', 'sendto', 'recvfrom', 'BCryptOpenAlgorithmProvider', 'BCryptGenRandom', 'GetModuleHandleW',
               'GetProcAddress', 'QueryPerformanceCounter')

    def load(self) -> tuple[Net, list]:
        folder = Path(tempfile.mkdtemp(prefix='iln-quiet-'))
        self.addCleanup(shutil.rmtree, folder, ignore_errors=True)
        net = Net(shutil.copy(module_path(), folder / 'net.dll'))
        self.addCleanup(net_api.kernel32.FreeLibrary, ctypes.c_void_p(net.dll._handle))
        called: list = []
        prototype = ctypes.WINFUNCTYPE(ctypes.c_size_t, *[ctypes.c_size_t] * 8)

        def watch(name):
            return lambda real: lambda *args: (called.append(name), real(*args))[1]

        for name in self.WATCHED:
            net.patch(name, prototype, watch(name))
        return net, called

    def handles(self) -> int:
        count = ctypes.c_uint32()
        net_api.kernel32.GetProcessHandleCount(ctypes.c_void_p(-1), ctypes.byref(count))
        return count.value

    def test_nothing_is_opened_before_host_or_connect(self):
        net, called = self.load()
        self.assertEqual(net.abi(), C['ILN_ABI'])
        self.assertEqual(net.events(), [])
        self.assertEqual(net.info()['state'], C['ILN_IDLE'])
        self.assertEqual(net.send(0, 0, b'x', 1, 1), C['ILN_E_STATE'])
        self.assertEqual([net.answer(1, 1, 1), net.rights(1, 1), net.kick(1)], [C['ILN_E_STATE']] * 3)
        self.assertEqual(net.token(bytes(32), 32), 0)
        net.close()
        self.assertEqual(called, [])

    def test_refused_arguments_open_nothing(self):
        net, called = self.load()
        good = (b'password', b'name', b'build')
        for route in (0, 4, 0xFFFFFFFF):
            self.assertEqual(net.host(route, *good), C['ILN_E_ARGUMENT'])
        for i in range(3):
            for bad in (None, b'', b'x' * 64, b'x' * 5000):
                text = [*good[:i], bad, *good[i + 1:]]
                self.assertEqual(net.host(LAN, *text), C['ILN_E_ARGUMENT'])
                self.assertEqual(net.connect(LAN, *text, None), C['ILN_E_ARGUMENT'])
        for address in (b'', b'1.2.3', b'1.2.3.4.5', b'256.1.1.1', b'1.2.3.4:', b'1.2.3.4:0', b'1.2.3.4:65536', b'example.org', b'1.2.3.4 ', b'0.0.0.0',
                        b'1' * 5000, b'-1.2.3.4', b'1..2.3', b'99999999999.1.1.1'):
            self.assertEqual(net.connect(LAN, *good, address), C['ILN_E_ARGUMENT'], address)
        self.assertEqual(net.connect(STEAM, *good, b'1.2.3.4'), C['ILN_E_ARGUMENT'])
        self.assertEqual(net.token(b'short', 5), C['ILN_E_ARGUMENT'])
        self.assertEqual([net.own_name(None, 64), net.own_name(b'x', 0)], [C['ILN_E_ARGUMENT']] * 2)
        self.assertEqual(net.status(None), C['ILN_E_ARGUMENT'])
        self.assertEqual(called, [])

    def test_close_gives_everything_back(self):
        net, called = self.load()
        port = free_port()
        net_api.stay_on_this_pc(net, port, [])
        for _ in range(2):
            self.assertEqual(net.host(LOCAL, b'pw', b'name', b'build'), 0)
            net.events()
            net.close()
        before = self.handles()
        for _ in range(5):
            self.assertEqual(net.host(LOCAL, b'pw', b'name', b'build'), 0)
            net.events()
            net.close()
            self.assertEqual(net.connect(LOCAL, b'pw', b'name', b'build', None), 0)
            net.events()
            net.close()
        self.assertLessEqual(self.handles(), before)
        self.assertIn('bind', called)
        called.clear()
        net.events()
        net.info()
        net.close()
        self.assertEqual(called, [])


if __name__ == '__main__':
    unittest.main()
