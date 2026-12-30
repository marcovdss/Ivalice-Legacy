"""Processes, a lossy line and an independent friend in Python, for the network tests. Everything stays on 127.0.0.1."""
from __future__ import annotations

import atexit
import base64
import ctypes
import hashlib
import hmac
import heapq
import importlib.util
import json
import os
import random
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

from net_api import ALL, C, NET, Net, disguise, kernel32, run_clock, stay_on_this_pc

spec = importlib.util.spec_from_file_location('ivalice_net_build', NET / 'build.py')
net_build = importlib.util.module_from_spec(spec)
sys.modules['ivalice_net_build'] = net_build
spec.loader.exec_module(net_build)

COMPILER = Path(os.environ.get('IVALICE_LEGACY_CXX', 'C:/msys64/ucrt64/bin/g++.exe'))
CAN_BUILD = os.name == 'nt' and COMPILER.is_file()
CACHE = NET / 'build' / 'test-cache'
PASSWORD = 'the red moon rises'
BUILD_ID = 'legacy-0.2.0+abcdef'
LAN, STEAM, LOCAL = C['ILN_ROUTE_LAN'], C['ILN_ROUTE_STEAM'], C['ILN_ROUTE_LOCAL']


def module_path() -> Path:
    """The shipped DLL, built once per source state."""
    digest = hashlib.sha256()
    for path in sorted([*NET.glob('*.py'), *NET.glob('*.json'), *NET.glob('*.def'), *NET.glob('src/*'), *NET.glob('include/*'),
                        *NET.glob('testsupport/*')]):
        digest.update(path.name.encode() + path.read_bytes())
    folder = CACHE / digest.hexdigest()[:16]
    if not (folder / 'done').is_file():
        for old in CACHE.glob('*'):
            shutil.rmtree(old, ignore_errors=True)
        net_build.build(COMPILER, folder)
        net_build.build_standin(COMPILER, folder / 'steam')
        net_build.build_bench(COMPILER, folder)
        (folder / 'done').write_text('')
    return folder / net_build.DLL_NAME


def standin_path() -> Path:
    return module_path().parent / 'steam' / net_build.STANDIN_NAME


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


class Peer:
    """A process with its own copy of the module."""
    running: list['Peer'] = []

    def __init__(self, port: int, **options):
        options = {'dll': str(module_path()), 'port': port, **options}
        self.log = []
        self.at = 0
        self.process = subprocess.Popen([sys.executable, '-B', str(Path(__file__).with_name('net_peer.py')), json.dumps(options)],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, creationflags=subprocess.CREATE_NO_WINDOW)
        Peer.running.append(self)

    def do(self, name: str, *args):
        self.order(name, *args)
        return self.answer()

    def order(self, name: str, *args):
        self.process.stdin.write(json.dumps({'do': name, 'args': args}) + '\n')
        self.process.stdin.flush()

    def answer(self):
        line = self.process.stdout.readline()
        if not line:
            raise AssertionError(f'the peer process died with {self.process.wait()}')
        return json.loads(line)

    def host(self, route=LAN, password=PASSWORD, name='Host One', build=BUILD_ID):
        return self.do('host', route, password, name, build)

    def connect(self, address=None, route=LAN, password=PASSWORD, name='Friend One', build=BUILD_ID):
        return self.do('connect', route, password, name, build, address)

    def send(self, data: bytes, peer=ALL, stream=0, reliable=1):
        return self.do('send', peer, stream, base64.b64encode(data).decode(), reliable)

    def pull(self) -> list[dict]:
        new = self.do('events')
        for e in new:
            e['data'] = base64.b64decode(e['data'])
        self.log += new
        return new

    def wait(self, kind: str, timeout: float = 10, **want) -> dict:
        """The next event of a kind with these fields; events before it stay in the log."""
        end = time.time() + timeout
        while True:
            self.pull()
            while self.at < len(self.log):
                e = self.log[self.at]
                self.at += 1
                if e['kind'] == kind and all(e[k] == v for k, v in want.items()):
                    return e
            if time.time() > end:
                seen = [(e['kind'], e['peer'], e['reason'], e['state'], e['text']) for e in self.log if e['kind'] != 'MESSAGE'][-12:]
                raise AssertionError(f'no {kind} {want} within {timeout} s; last events {seen}, {self.do("info")}')
            time.sleep(0.01)

    def messages(self) -> list[dict]:
        self.pull()
        return [e for e in self.log if e['kind'] == 'MESSAGE']

    def kill(self):
        self.process.kill()
        self.process.wait()
        self.close()

    def close(self):
        if self in Peer.running:
            Peer.running.remove(self)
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
        for peer in list(cls.running):
            peer.close()


atexit.register(Peer.close_all)


def join(host: Peer, friend: Peer, address=None, rights: int = 1, name: str = 'Friend One', **how) -> int:
    """Connects a friend and lets them in; returns the peer number on the host."""
    assert friend.connect(address, name=name, **how) == 0
    peer = host.wait('ASKS', text=name)['peer']
    assert host.do('answer', peer, 1, rights) == 0
    host.wait('PEER_IN', peer=peer)
    friend.wait('PEER_IN', peer=0)
    return peer


class Line:
    """A UDP line in front of a host that loses, doubles, delays and records packets."""

    def __init__(self, port: int, loss=0.0, double=0.0, late=0.0, seed=1):
        self.port, self.loss, self.double, self.late = port, loss, double, late
        self.random = random.Random(seed)
        self.packets: list[bytes] = []
        self.cut = False
        self.passes = lambda data, to_host: True
        self.counts = {'in': 0, 'lost': 0, 'doubled': 0}
        self.front = self.socket()
        self.address = f'127.0.0.1:{self.front.getsockname()[1]}'
        self.back: dict = {}
        self.waiting: list = []
        self.stop = False
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    @staticmethod
    def socket():
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 21)
        s.bind(('127.0.0.1', 0))
        s.setblocking(False)
        return s

    def run(self):
        order = 0
        while not self.stop:
            sockets = [self.front, *self.back.values()]
            wait = max(0.0, min(0.05, self.waiting[0][0] - time.perf_counter())) if self.waiting else 0.05
            for s in select.select(sockets, [], [], wait)[0]:
                for _ in range(64):
                    try:
                        data, source = s.recvfrom(2048)
                    except BlockingIOError:
                        break
                    except OSError:
                        continue
                    if s is self.front:
                        if source not in self.back:
                            self.back[source] = self.socket()
                        path = (self.back[source], ('127.0.0.1', self.port))
                    else:
                        path = (self.front, next(k for k, v in self.back.items() if v is s))
                    self.packets.append(data)
                    self.counts['in'] += 1
                    if self.cut or not self.passes(data, s is self.front) or self.random.random() < self.loss:
                        self.counts['lost'] += 1
                        continue
                    copies = 1 + (self.random.random() < self.double)
                    self.counts['doubled'] += copies - 1
                    for _ in range(copies):
                        order += 1
                        heapq.heappush(self.waiting, (time.perf_counter() + self.random.random() * self.late, order, data, path))
            while self.waiting and self.waiting[0][0] <= time.perf_counter():
                _, _, data, (out, target) = heapq.heappop(self.waiting)
                try:
                    out.sendto(data, target)
                except OSError:
                    pass

    def close(self):
        self.stop = True
        self.thread.join()
        for s in [self.front, *self.back.values()]:
            s.close()


class Gcm:
    """AES-256-GCM through Windows CNG."""
    lib = ctypes.WinDLL('bcrypt') if os.name == 'nt' else None

    class Info(ctypes.Structure):
        _fields_ = [('size', ctypes.c_ulong), ('version', ctypes.c_ulong), ('nonce', ctypes.c_char_p), ('nonce_len', ctypes.c_ulong),
                    ('head', ctypes.c_char_p), ('head_len', ctypes.c_ulong), ('tag', ctypes.c_void_p), ('tag_len', ctypes.c_ulong),
                    ('mac', ctypes.c_void_p), ('mac_len', ctypes.c_ulong), ('aad_len', ctypes.c_ulong), ('data_len', ctypes.c_ulonglong),
                    ('flags', ctypes.c_ulong)]

    def __init__(self, key: bytes):
        self.algorithm, self.key = ctypes.c_void_p(), ctypes.c_void_p()
        mode = ctypes.create_unicode_buffer('ChainingModeGCM')
        assert self.lib.BCryptOpenAlgorithmProvider(ctypes.byref(self.algorithm), 'AES', None, 0) == 0
        assert self.lib.BCryptSetProperty(self.algorithm, 'ChainingMode', mode, ctypes.sizeof(mode), 0) == 0
        assert self.lib.BCryptGenerateSymmetricKey(self.algorithm, ctypes.byref(self.key), None, 0, key, len(key), 0) == 0

    def run(self, function, number: int, head: bytes, body: bytes, tag):
        nonce = bytes(4) + struct.pack('<Q', number)
        info = self.Info(ctypes.sizeof(self.Info), 1, nonce, 12, head, len(head), ctypes.cast(tag, ctypes.c_void_p), 16, None, 0, 0, 0, 0)
        out, done = ctypes.create_string_buffer(max(1, len(body))), ctypes.c_ulong()
        status = function(self.key, body, len(body), ctypes.byref(info), None, 0, out, len(body), ctypes.byref(done), 0)
        return None if status else out.raw[:len(body)]

    def seal(self, number: int, head: bytes, body: bytes) -> bytes:
        tag = ctypes.create_string_buffer(16)
        return self.run(self.lib.BCryptEncrypt, number, head, body, tag) + tag.raw

    def open(self, number: int, head: bytes, sealed: bytes):
        return self.run(self.lib.BCryptDecrypt, number, head, sealed[:-16], ctypes.create_string_buffer(sealed[-16:], 16))

    def close(self):
        self.lib.BCryptDestroyKey(self.key)
        self.lib.BCryptCloseAlgorithmProvider(self.algorithm, 0)


def stretched(password: str) -> tuple[bytes, bytes]:
    return (hashlib.pbkdf2_hmac('sha256', password.encode(), b'Ivalice Legacy online, tag 1', 200000, 16),
            hashlib.pbkdf2_hmac('sha256', password.encode(), b'Ivalice Legacy online, key 1', 200000, 32))


class Stranger:
    """A friend written from the packet layout alone, able to send what the module never would."""

    def __init__(self, port: int, password: str = PASSWORD, keys=None):
        self.tag, self.key = keys or stretched(password)
        self.socket = Line.socket()
        self.target = ('127.0.0.1', port)
        self.nonce = os.urandom(16)
        self.number = 1
        self.out = self.back = None

    def send(self, data: bytes):
        self.socket.sendto(data, self.target)

    def receive(self, timeout: float = 2.0) -> bytes:
        while select.select([self.socket], [], [], timeout)[0]:
            try:
                return self.socket.recv(2048)
            except ConnectionResetError:
                pass
        return b''

    def hello(self, direct=1) -> bytes:
        return (b'ILN1\x01' + bytes([direct]) + self.tag + self.nonce).ljust(96, b'\0')

    def mac(self, label: bytes, host_nonce: bytes) -> bytes:
        return hmac.new(self.key, label + self.nonce + host_nonce, 'sha256').digest()

    def proof(self, challenge: bytes, name=b'Stranger', build=BUILD_ID.encode(), token=b'', check=True) -> bytes:
        assert len(challenge) == 69 and challenge[:21] == b'ILN1\x02' + self.nonce
        host_nonce = challenge[21:37]
        assert not check or challenge[37:] == self.mac(b'host proof', host_nonce)
        self.out, self.back = Gcm(self.mac(b'to host', host_nonce)), Gcm(self.mac(b'to friend', host_nonce))
        self.session = self.mac(b'session', host_nonce)[:4]
        head = b'ILN1\x04' + self.nonce + host_nonce + self.mac(b'friend proof', host_nonce)
        intro = name.ljust(64, b'\0') + build.ljust(64, b'\0') + bytes([bool(token)]) + token.ljust(32, b'\0')
        return head + self.out.seal(0, head, intro)

    def sealed(self, body: bytes, kind: int = 0xD1, number: int | None = None) -> bytes:
        if number is None:
            number, self.number = self.number, self.number + 1
        head = bytes([kind]) + self.session + struct.pack('<Q', number)
        return head + self.out.seal(number, head, body)

    def opened(self, packet: bytes):
        return self.back.open(struct.unpack_from('<Q', packet, 5)[0], packet[:13], packet[13:])

    def join(self, let_in, **intro):
        """The whole handshake; let_in answers for the host."""
        self.send(self.hello())
        self.send(self.proof(self.receive(), **intro))
        let_in()

    def close(self):
        self.socket.close()
        for gcm in (self.out, self.back):
            if gcm:
                gcm.close()


def segment(stream: int, number: int, data: bytes) -> bytes:
    return struct.pack('<BBIH', 3, stream, number, len(data)) + data


def loose(stream: int, order: int, data: bytes) -> bytes:
    return struct.pack('<BBIH', 2, stream, order, len(data)) + data


def ack(top: int, bits: bytes = bytes(32)) -> bytes:
    return struct.pack('<BQH', 1, top, 0) + bits


class Room:
    """Several copies of the module in this process, polled by hand."""

    def __init__(self, case):
        self.folder = Path(tempfile.mkdtemp(prefix='iln-room-'))
        self.port = free_port()
        self.games: list[Net] = []
        self.log: list[tuple[int, dict]] = []
        self.keys = None
        self.strangers: list[Stranger] = []
        self.hosts: dict[int, int] = {}
        case.addCleanup(self.close)

    def game(self, speed: float = 0, patch_send: bool = False, masks: bool = False) -> Net:
        """masks: strangers of this room can have an address of their own."""
        net = Net(shutil.copy(module_path(), self.folder / f'game{len(self.games)}.dll'))
        stay_on_this_pc(net, self.port, [], patch_send or masks)
        if masks:
            disguise(net, self.hosts)
        if speed:
            run_clock(net, speed)
        self.games.append(net)
        return net

    def step(self) -> list[tuple[int, dict]]:
        new = [(i, e) for i, game in enumerate(self.games) for e in game.events()]
        self.log += new
        return new

    def run(self, until=None, seconds: float = 10, tick: float = 0.002, each=None):
        """Polls every game until an event satisfies until(game number, event); None when the time is up."""
        end = time.time() + seconds
        while time.time() < end:
            if each:
                each()
            for i, e in self.step():
                if until and until(i, e):
                    return e
            time.sleep(tick)
        return None

    def of(self, game: int, kind: str) -> list[dict]:
        return [e for i, e in self.log if i == game and e['kind'] == kind]

    def host(self, game: int = 0, route: int = C['ILN_ROUTE_LAN'], name: str = 'Host One'):
        assert self.games[game].host(route, PASSWORD.encode(), name.encode(), BUILD_ID.encode()) == 0

    def connect(self, game: int, name: str = 'Friend One', password: str = PASSWORD, port: int = 0):
        address = f'127.0.0.1:{port or self.port}'.encode()
        assert self.games[game].connect(C['ILN_ROUTE_LAN'], password.encode(), name.encode(), BUILD_ID.encode(), address) == 0

    def join(self, game: int, name: str = 'Friend One') -> int:
        self.connect(game, name)
        asks = self.run(lambda i, e: i == 0 and e['kind'] == 'ASKS')
        self.games[0].answer(asks['peer'], 1, 1)
        assert self.run(lambda i, e: i == game and e['kind'] == 'PEER_IN')
        return asks['peer']

    def stranger(self, address: int = 0) -> 'Stranger':
        stranger = Stranger(self.port, keys=self.keys)
        if address:
            self.hosts[stranger.socket.getsockname()[1]] = 0x0A000000 + address
        self.keys = (stranger.tag, stranger.key)
        self.strangers.append(stranger)
        return stranger

    def greet(self, stranger: 'Stranger', **intro):
        """The handshake up to the proof; False when the host does not answer the greeting."""
        stranger.send(stranger.hello())
        end = time.time() + 2
        while not select.select([stranger.socket], [], [], 0.001)[0]:
            self.step()
            if time.time() > end:
                return False
        stranger.send(stranger.proof(stranger.receive(), **intro))
        return True

    def enter(self, address: int = 0, **intro) -> tuple['Stranger', int]:
        stranger = self.stranger(address)
        assert self.greet(stranger, **intro)
        asks = self.run(lambda i, e: i == 0 and e['kind'] == 'ASKS')
        self.games[0].answer(asks['peer'], 1, 1)
        return stranger, asks['peer']

    def close(self):
        for stranger in self.strangers:
            stranger.close()
        for game in self.games:
            game.close()
            kernel32.FreeLibrary(ctypes.c_void_p(game.dll._handle))
        shutil.rmtree(self.folder, ignore_errors=True)
