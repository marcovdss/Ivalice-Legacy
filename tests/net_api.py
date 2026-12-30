"""ctypes view of ivalice-legacy-net.dll for the network tests, with patches on its import table."""
from __future__ import annotations

import ctypes
import re
import struct
from ctypes import wintypes
from pathlib import Path

NET = Path(__file__).resolve().parents[1] / 'native' / 'net'
HEADER = (NET / 'include' / 'iln.h').read_text(encoding='utf-8')
C = {name: int(value) for name, value in re.findall(r'^\s+(ILN_\w+) = (-?\d+)', HEADER, re.M)}
C.update({name: int(value, 0) for name, value in re.findall(r'^#define (ILN_\w+) (\w+?)u?(?:\s|$)', HEADER, re.M)})
ALL = 0xFFFFFFFF
KINDS = {v: k[7:] for k, v in C.items() if k.startswith('ILN_EV_')}


class Event(ctypes.Structure):
    _fields_ = [('kind', ctypes.c_uint32), ('peer', ctypes.c_uint32), ('reason', ctypes.c_uint32), ('state', ctypes.c_uint32),
                ('rights', ctypes.c_uint32), ('stream', ctypes.c_uint32), ('len', ctypes.c_uint32), ('reliable', ctypes.c_uint8),
                ('returned', ctypes.c_uint8), ('reserved', ctypes.c_uint8 * 2), ('data', ctypes.c_void_p),
                ('text', ctypes.c_char * C['ILN_TEXT_MAX']), ('host_build', ctypes.c_char * C['ILN_NAME_MAX']),
                ('friend_build', ctypes.c_char * C['ILN_NAME_MAX'])]


class PeerStatus(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in ('peer', 'present', 'rights', 'round_trip_ms', 'loss_permille', 'queued', 'silent_ms')]
    _fields_ += [('name', ctypes.c_char * C['ILN_NAME_MAX'])]


class Status(ctypes.Structure):
    _fields_ = [('state', ctypes.c_uint32), ('route', ctypes.c_uint32), ('peers', ctypes.c_uint32), ('last_error', ctypes.c_uint32),
                ('packets_in', ctypes.c_uint64), ('packets_bad', ctypes.c_uint64), ('last_error_text', ctypes.c_char * C['ILN_TEXT_MAX']),
                ('peer', PeerStatus * C['ILN_FRIENDS'])]


kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
kernel32.VirtualProtect.argtypes = [ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]


class Net:
    def __init__(self, path):
        self.dll = ctypes.CDLL(str(path))
        u32, text = ctypes.c_uint32, ctypes.c_char_p
        for name, args in {'iln_host': [u32, text, text, text], 'iln_connect': [u32, text, text, text, text], 'iln_close': [],
                           'iln_poll': [ctypes.c_void_p, u32], 'iln_answer': [u32] * 3, 'iln_rights': [u32] * 2, 'iln_kick': [u32],
                           'iln_send': [u32, u32, ctypes.c_char_p, u32, u32], 'iln_status': [ctypes.c_void_p],
                           'iln_token': [ctypes.c_char_p, u32], 'iln_own_name': [ctypes.c_char_p, u32], 'iln_abi': []}.items():
            function = getattr(self.dll, name)
            function.argtypes = args
            function.restype = u32 if name == 'iln_abi' else None if name == 'iln_close' else ctypes.c_int32
            setattr(self, name[4:], function)
        self.buffer = (Event * 64)()
        self.kept = []

    def import_slot(self, name: str) -> int:
        base = self.dll._handle

        def u32(at):
            return ctypes.c_uint32.from_address(base + at).value

        directory = u32(u32(0x3C) + 24 + 112 + 8)
        while u32(directory + 12):
            names, slots = u32(directory), u32(directory + 16)
            i = 0
            while entry := ctypes.c_uint64.from_address(base + names + i * 8).value:
                if ctypes.string_at(base + entry + 2).decode() == name:
                    return base + slots + i * 8
                i += 1
            directory += 20
        raise KeyError(name)

    def patch(self, name: str, prototype, make):
        """Replaces an import of the module; make gets the original function."""
        slot = ctypes.c_void_p.from_address(self.import_slot(name))
        replacement = prototype(make(prototype(slot.value)))
        self.kept.append(replacement)
        old = wintypes.DWORD()
        kernel32.VirtualProtect(ctypes.addressof(slot), 8, 4, ctypes.byref(old))
        slot.value = ctypes.cast(replacement, ctypes.c_void_p).value

    def events(self, limit: int = 64) -> list[dict]:
        out = []
        for i in range(self.poll(self.buffer, limit)):
            e = self.buffer[i]
            out.append({'kind': KINDS[e.kind], 'peer': e.peer, 'reason': e.reason, 'state': e.state, 'rights': e.rights, 'stream': e.stream,
                        'reliable': e.reliable, 'returned': e.returned, 'data': ctypes.string_at(e.data, e.len) if e.len else b'',
                        'text': e.text.decode(), 'host_build': e.host_build.decode(), 'friend_build': e.friend_build.decode()})
        return out

    def info(self) -> dict:
        s = Status()
        self.status(ctypes.byref(s))
        peers = [{n: getattr(p, n) for n, _ in PeerStatus._fields_} for p in s.peer[:s.peers]]
        for p in peers:
            p['name'] = p['name'].decode()
        return {'state': s.state, 'route': s.route, 'last_error': s.last_error, 'last_error_text': s.last_error_text.decode(),
                'packets_in': s.packets_in, 'packets_bad': s.packets_bad, 'peers': peers}


SOCKADDR = struct.Struct('>2xHI')
BIND = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int, use_last_error=True)
SENDTO = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_int)
RECVFROM = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p)
CLOCK = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.POINTER(ctypes.c_int64))
LOOKUP = ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p)


def stay_on_this_pc(net: Net, port: int, sent_to: list, patch_send: bool = True):
    """Every socket is bound to 127.0.0.1 and nothing leaves for another address; the module's port becomes the test's."""
    def address(at: int, only_port: bool = False) -> int:
        where, host = SOCKADDR.unpack(ctypes.string_at(at, 8))
        if only_port:
            host = 0x7F000001
        elif host >> 24 != 127:
            sent_to.append(host)
            host = 0x7F000001
        ctypes.memmove(at + 2, struct.pack('>HI', port if where == C['ILN_PORT'] else where, host), 6)
        return at

    net.patch('bind', BIND, lambda real: lambda s, at, size: real(s, address(at, True), size))
    if patch_send:
        net.patch('sendto', SENDTO, lambda real: lambda s, data, n, flags, at, size: real(s, data, n, flags, address(at), size))


def disguise(net: Net, hosts: dict[int, int]):
    """Packets from these ports seem to come from these addresses. Needs patch_send, which brings the answers back to this PC."""
    def make(real):
        def receive(s, data, n, flags, at, size):
            got = real(s, data, n, flags, at, size)
            if got > 0:
                port, _ = SOCKADDR.unpack(ctypes.string_at(at, 8))
                if port in hosts:
                    ctypes.memmove(at + 4, struct.pack('>I', hosts[port]), 4)
            return got
        return receive
    net.patch('recvfrom', RECVFROM, make)


def run_clock(net: Net, speed: float):
    def make(real):
        start = ctypes.c_int64()
        kernel32.QueryPerformanceCounter(ctypes.byref(start))

        def clock(out):
            now = ctypes.c_int64()
            kernel32.QueryPerformanceCounter(ctypes.byref(now))
            out[0] = int(start.value + (now.value - start.value) * speed)
            return 1
        return clock
    net.patch('QueryPerformanceCounter', CLOCK, make)
