"""Processes for the co-op online tests: each has its own co-op test DLL and network DLL. Everything stays on 127.0.0.1."""
from __future__ import annotations

import atexit
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

import net_support
from coop_native_support import COMPILER, coop_build, scratch_dir, shared_build

NET_NAME = 'ivalice-legacy-net.dll'
CODE = 'red-moon-7431'
_paths: dict = {}

OTHER_ABI = '''#include "iln.h"
extern "C" {
uint32_t iln_abi(void) { return ILN_ABI + 1; }
int32_t iln_host(uint32_t, const char*, const char*, const char*) { __builtin_trap(); }
int32_t iln_connect(uint32_t, const char*, const char*, const char*, const char*) { __builtin_trap(); }
void iln_close(void) { __builtin_trap(); }
int32_t iln_poll(iln_event*, uint32_t) { __builtin_trap(); }
int32_t iln_answer(uint32_t, uint32_t, uint32_t) { __builtin_trap(); }
int32_t iln_rights(uint32_t, uint32_t) { __builtin_trap(); }
int32_t iln_kick(uint32_t) { __builtin_trap(); }
int32_t iln_send(uint32_t, uint32_t, const void*, uint32_t, uint32_t) { __builtin_trap(); }
int32_t iln_status(iln_status_info*) { __builtin_trap(); }
int32_t iln_token(const void*, uint32_t) { __builtin_trap(); }
int32_t iln_own_name(char*, uint32_t) { __builtin_trap(); }
}
'''


def folder() -> Path:
    if 'folder' not in _paths:
        _paths['folder'] = scratch_dir('ilc-online-test-')
    return _paths['folder']


def coop_dll() -> Path:
    if 'coop' not in _paths:
        shared_build('test', folder())
        _paths['coop'] = folder() / coop_build.TEST_DLL_NAME
    return _paths['coop']


def net_dll() -> Path:
    if 'net' not in _paths:
        (folder() / 'net').mkdir()
        _paths['net'] = Path(shutil.copy(net_support.module_path(), folder() / 'net' / NET_NAME))
    return _paths['net']


def recorder_dll() -> Path:
    if 'recorder' not in _paths:
        _paths['recorder'] = net_support.net_build.build_recorder(COMPILER, folder() / 'recorder')
    return _paths['recorder']


def other_abi_dll() -> Path:
    if 'other' not in _paths:
        out = folder() / 'other'
        out.mkdir()
        (out / 'other.cpp').write_text(OTHER_ABI, encoding='utf-8')
        subprocess.run([str(COMPILER), '-shared', '-O1', f'-I{net_support.NET / "include"}', str(out / 'other.cpp'),
                        str(net_support.NET / 'net.def'), '-static', '-o', str(out / NET_NAME)],
                       check=True, env=coop_build.tool_environment(COMPILER))
        _paths['other'] = out / NET_NAME
    return _paths['other']


FLOOD = '''
import sys, time
sys.path.insert(0, sys.argv[1])
import net_api
net = net_api.Net(sys.argv[2])
net_api.stay_on_this_pc(net, int(sys.argv[3]), [])
assert net.connect(1, sys.argv[5].encode(), b'Party One', sys.argv[4].encode(), None) == 0
what, end, inside = bytes.fromhex(sys.argv[9]), time.time() + float(sys.argv[6]), False
while time.time() < end:
    inside = any(e['kind'] == 'PEER_IN' for e in net.events()) or inside
    for i in range(int(sys.argv[7]) if inside else 0):
        net.send(0, 1, what, len(what), 0)
    if not inside or float(sys.argv[8]):
        time.sleep(float(sys.argv[8]) or 0.005)
net.close()
'''


def flood(port: int, build: str, seconds: float, messages: int, pause: float, what: bytes) -> subprocess.Popen:
    """A friend who joins and then sends this many messages at a time, without a pause as fast as one core can."""
    return subprocess.Popen([sys.executable, '-B', '-c', FLOOD, str(Path(__file__).parent), str(net_dll()), str(port), build, CODE, str(seconds),
                             str(messages), str(pause), what.hex()],
                            creationflags=subprocess.CREATE_NO_WINDOW)


class Game:
    """A process with the co-op module and, unless net is None, the network module. steam: the name there, None = no Steam."""
    running: list['Game'] = []

    def __init__(self, port: int, net='real', steam: str | None = 'Player One', recording: Path | None = None, **options):
        path = {'real': net_dll, 'other': other_abi_dll, 'recorder': recorder_dll}[net]() if net else None
        options = {'coop': str(coop_dll()), 'net': str(path) if path else None, 'port': port if net == 'real' else 0,
                   'steam': str(net_support.standin_path()) if steam is not None else None, 'steam_name': steam, **options}
        self.process = subprocess.Popen([sys.executable, '-B', str(Path(__file__).with_name('coop_online_peer.py')), json.dumps(options)],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, creationflags=subprocess.CREATE_NO_WINDOW,
                                        env={**os.environ, 'IVALICE_LEGACY_RECORDING': str(recording)} if recording else None)
        Game.running.append(self)

    def order(self, order: str, /, *args, **how):
        self.process.stdin.write(json.dumps({'do': order, 'args': args, 'how': how}) + '\n')
        self.process.stdin.flush()

    def answer(self):
        line = self.process.stdout.readline()
        if not line:
            raise AssertionError(f'the game process died with {self.process.wait()}')
        return json.loads(line)

    def do(self, order: str, /, *args, **how):
        self.order(order, *args, **how)
        return self.answer()

    def host(self, password=CODE, route='LAN') -> int:
        return self.do('open', 'HOST', route, password)

    def connect(self, port: int = 0, password=CODE, name='Party One', route='LAN', address=None) -> int:
        address = f'127.0.0.1:{port}' if port else address or ''
        self.do('steam_name', name)
        return self.do('open', 'CONNECT', route, password, address)

    def status(self) -> dict:
        return self.do('status')

    def wait(self, until, timeout: float = 10) -> dict:
        """The first status for which until(status) is true."""
        end = time.time() + timeout
        while True:
            status = self.status()
            if until(status):
                return status
            if time.time() > end:
                raise AssertionError(f'not within {timeout} s: {status}')
            time.sleep(0.01)

    def kill(self):
        self.process.kill()
        self.process.stdout.read()   # a venv's python.exe is a launcher: the game is its child and ends a moment later
        self.close()

    def close(self):
        if self in Game.running:
            Game.running.remove(self)
        for pipe in (self.process.stdin, self.process.stdout):
            try:
                pipe.close()
            except OSError:
                pass
        try:
            self.process.wait(5)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()

    @classmethod
    def close_all(cls):
        for game in list(cls.running):
            game.close()


atexit.register(Game.close_all)
