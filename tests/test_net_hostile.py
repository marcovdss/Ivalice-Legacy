from __future__ import annotations

import os
import random
import socket
import struct
import time
import unittest

from net_api import C
from net_support import BUILD_ID, CAN_BUILD, Gcm, Line, Peer, Stranger, join
from test_net_join import NetCase

STORM = 100_000


def segment(stream: int, number: int, data: bytes) -> bytes:
    return struct.pack('<BBIH', 3, stream, number, len(data)) + data


def loose(stream: int, order: int, data: bytes) -> bytes:
    return struct.pack('<BBIH', 2, stream, order, len(data)) + data


def ack(top: int, bits: bytes = bytes(32)) -> bytes:
    return struct.pack('<BQH', 1, top, 0) + bits


def spoil(rng: random.Random, genuine: list[bytes]) -> bytes:
    kind = rng.randrange(6)
    if kind == 0:
        return rng.randbytes(rng.randrange(1, 1400))
    packet = bytearray(rng.choice(genuine))
    if kind == 1:
        return bytes(packet[:rng.randrange(1, len(packet))])
    if kind == 2:
        for _ in range(rng.randrange(1, 9)):
            packet[rng.randrange(len(packet))] ^= 1 << rng.randrange(8)
        return bytes(packet)
    if kind == 3:
        return bytes(packet) + rng.randbytes(rng.randrange(1, 300))
    if kind == 4:
        head = rng.choice([5, 13])
        return bytes(packet[:head]) + rng.randbytes(rng.randrange(0, 1190))
    return bytes(packet)


class HostilePacketTest(NetCase):
    def test_storm_of_garbage_and_cut_packets(self):
        line = self.line()
        host, friend = self.peer(tick=0.001), self.peer(tick=0.001)
        host.host()
        peer = join(host, friend, line.address)
        host.send(b'a' * 3000)
        friend.send(b'b' * 3000, peer=0)
        friend.wait('MESSAGE')
        host.wait('MESSAGE')
        host.do('rights', peer, 2)
        friend.wait('RIGHTS')
        genuine = [p for p in line.packets if p]
        self.assertGreaterEqual({p[4] for p in genuine if p[:4] == b'ILN1'}, {1, 2, 4})
        client, back = next(iter(line.back.items()))
        rng = random.Random(20)
        stranger = Line.socket()
        self.addCleanup(stranger.close)
        ways = [(back, ('127.0.0.1', self.port), host), (line.front, client, friend), (stranger, ('127.0.0.1', self.port), host)]
        before = [p.do('info') for p in (host, friend)]
        for batch in range(STORM // 100):
            sender, target, receiver = ways[batch % 3]
            for _ in range(100):
                sender.sendto(spoil(rng, genuine), target)
            receiver.do('info')
        time.sleep(0.5)
        after = [p.do('info') for p in (host, friend)]
        seen = sum(a['packets_in'] - b['packets_in'] for a, b in zip(after, before))
        bad = sum(a['packets_bad'] - b['packets_bad'] for a, b in zip(after, before))
        print(f'\nstorm: {STORM} sent, {seen} read, {bad} counted as bad')
        self.assertGreaterEqual(seen, STORM)
        self.assertGreater(bad, STORM * 0.6)
        host.send(b'still here')
        friend.send(b'me too', peer=0)
        self.assertEqual(friend.wait('MESSAGE')['data'], b'still here')
        self.assertEqual(host.wait('MESSAGE')['data'], b'me too')
        for side in (host, friend):
            self.assertEqual([e for e in side.log if e['kind'] in ('PEER_OUT', 'ERROR')], [])
            self.assertEqual(len(side.messages()), 2)


class DishonestFriendTest(NetCase):
    """Packets with a valid seal and a broken inside: that peer goes, the others and the game stay."""

    def setUp(self):
        super().setUp()
        self.host = self.peer(tick=0.002)
        self.host.host()
        self.friend = self.peer()
        join(self.host, self.friend, self.here())
        self.keys = None

    def inside(self) -> tuple[Stranger, int]:
        stranger = Stranger(self.port, keys=self.keys)
        self.addCleanup(stranger.close)
        self.keys = (stranger.tag, stranger.key)
        found = []

        def let_in():
            found.append(self.host.wait('ASKS', text='Stranger')['peer'])
            self.host.do('answer', found[0], 1, 0)
            self.host.wait('PEER_IN', peer=found[0])

        stranger.join(let_in)
        return stranger, found[0]

    def test_an_honest_stranger_is_understood(self):
        stranger, peer = self.inside()
        stranger.send(stranger.sealed(segment(4, 0, struct.pack('<I', 5) + b'hello')))
        got = self.host.wait('MESSAGE', peer=peer)
        self.assertEqual((got['data'], got['stream']), (b'hello', 4))
        self.host.send(b'answer', peer=peer, stream=6)
        bodies = []
        while (packet := stranger.receive(0.5)) and len(bodies) < 20:
            bodies.append(stranger.opened(packet))
            stranger.send(stranger.sealed(ack(struct.unpack_from('<Q', packet, 5)[0], b'\x01' + bytes(31))))
        self.assertNotIn(None, bodies)
        answer = segment(6, 0, struct.pack('<I', 6) + b'answer')
        self.assertEqual(len([b for b in bodies if b.endswith(answer)]), 1)

    def test_each_broken_inside_drops_only_that_peer(self):
        length = struct.pack('<I', 8)
        cases = {
            'unknown frame': b'\x09', 'cut confirmation': ack(0)[:-1], 'confirms the future': ack(1 << 40),
            'cut head': segment(0, 0, b'')[:5], 'longer than the packet': struct.pack('<BBIH', 3, 0, 0, 50) + b'x',
            'stream too high': segment(9, 0, length), 'control from a friend': segment(8, 0, length), 'loose control': loose(8, 1, b'x'),
            'empty segment': segment(0, 0, b''), 'no length': segment(0, 0, b'abc'), 'over a megabyte': segment(0, 0, struct.pack('<I', (1 << 20) + 1)),
            'more than announced': segment(0, 0, length + b'123456789'), 'far ahead': segment(0, 256, length),
            'message in a message': segment(0, 0, length + b'1234') + segment(0, 1, b'56789'), 'big segment': loose(0, 1, b'x' * 1101),
        }
        for name, body in cases.items():
            with self.subTest(name):
                stranger, peer = self.inside()
                stranger.send(stranger.sealed(body))
                self.host.wait('PEER_OUT', peer=peer, reason=C['ILN_BAD_DATA'], timeout=3)
        stranger, peer = self.inside()
        stranger.send(stranger.sealed(b'short', kind=0xD2))
        self.host.wait('PEER_OUT', peer=peer, reason=C['ILN_BAD_DATA'], timeout=3)
        self.still_playing()

    def test_random_insides(self):
        rng = random.Random(77)
        for _ in range(60):
            stranger, peer = self.inside()
            for _ in range(40):
                parts = []
                for _ in range(rng.randrange(1, 4)):
                    data = rng.randbytes(rng.choice([0, 1, 4, 30, 300]))
                    parts.append(rng.choice([
                        rng.randbytes(rng.randrange(1, 60)), ack(rng.choice([0, 1, 2, 3, 500]), rng.randbytes(32)),
                        segment(rng.randrange(10), rng.choice([0, 1, 2, 255, 300, 1 << 31]), data),
                        segment(rng.randrange(8), 0, struct.pack('<I', len(data)) + data), loose(rng.randrange(9), rng.randrange(1 << 32), data), b'\x04']))
                stranger.send(stranger.sealed(b''.join(parts)[:1171]))
            stranger.send(stranger.sealed(b'\xff'))
            self.host.wait('PEER_OUT', peer=peer, timeout=5)
        self.still_playing()

    def test_a_replayed_packet_counts_once(self):
        stranger, peer = self.inside()
        packet = stranger.sealed(loose(0, 1, b'once'))
        for _ in range(5):
            stranger.send(packet)
        stranger.send(stranger.sealed(loose(0, 2, b'end')))
        self.host.wait('MESSAGE', data=b'end')
        self.assertEqual([e['data'] for e in self.host.messages() if e['peer'] == peer], [b'once', b'end'])

    def test_a_flood_of_tiny_messages_does_not_fill_the_memory(self):
        stranger, peer = self.inside()
        order = 0
        for _ in range(1500):
            body = b''
            while len(body) < 1100:
                order += 1
                body += loose(0, order, b'')
            stranger.send(stranger.sealed(body))
        self.still_playing()
        self.host.do('kick', peer)

    def test_messages_before_the_answer_are_not_accepted(self):
        stranger = Stranger(self.port)
        self.addCleanup(stranger.close)
        stranger.join(lambda: self.host.wait('ASKS', text='Stranger'))
        stranger.send(stranger.sealed(segment(0, 0, struct.pack('<I', 1) + b'x')))
        self.host.wait('PEER_OUT', reason=C['ILN_BAD_DATA'])
        self.assertEqual(self.host.messages(), [])

    def test_a_name_is_cleaned(self):
        stranger = Stranger(self.port)
        self.addCleanup(stranger.close)
        stranger.join(lambda: None, name=b'\x1b[2J\xc3\xa9\xff\xe2\x82')
        self.assertEqual(self.host.wait('ASKS')['text'], '?[2J\u00e9???')

    def still_playing(self):
        self.friend.send(b'fine', peer=0)
        self.host.wait('MESSAGE', data=b'fine', timeout=20)
        self.assertEqual([e for e in self.friend.log if e['kind'] == 'PEER_OUT'], [])


class DishonestHostTest(NetCase):
    def meet(self, friend: Peer):
        """Plays the host up to the point where the friend waits for the answer; returns a sender of sealed bodies."""
        friend.do('connect', C['ILN_ROUTE_LAN'], 'the red moon rises', 'Friend One', BUILD_ID, self.here())
        me = Stranger(self.port, keys=self.keys)
        self.keys = (me.tag, me.key)
        me.socket.close()
        me.socket = self.server
        hello = self.next(1)
        me.nonce, host_nonce = hello[22:38], os.urandom(16)
        me.send = lambda data: self.server.sendto(data, self.client)
        me.send(b'ILN1\x02' + me.nonce + host_nonce + me.mac(b'host proof', host_nonce))
        self.next(4)
        me.out, me.back = Gcm(me.mac(b'to friend', host_nonce)), Gcm(me.mac(b'to host', host_nonce))
        me.session = me.mac(b'session', host_nonce)[:4]
        return me

    def next(self, kind: int) -> bytes:
        end = time.time() + 5
        while time.time() < end:
            try:
                data, self.client = self.server.recvfrom(2048)
            except OSError:
                time.sleep(0.002)
                continue
            if data[:5] == b'ILN1' + bytes([kind]):
                return data
        raise AssertionError(f'no packet of kind {kind}')

    def test_broken_answers_end_the_visit_and_nothing_else(self):
        self.keys = None
        self.server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.server.bind(('127.0.0.1', self.port))
        self.server.setblocking(False)
        self.addCleanup(self.server.close)
        friend = self.peer(tick=0.002)
        welcome = b'\x01' + struct.pack('<I', 3) + bytes(range(32)) + b'Host'.ljust(64, b'\0')

        def control(body, number=0):
            return segment(8, number, struct.pack('<I', len(body)) + body)

        for name, body in {'message before the welcome': segment(0, 0, struct.pack('<I', 1) + b'x'), 'rights before the welcome': control(b'\x02\0\0\0\0'),
                           'short welcome': control(welcome[:-1]), 'long control': segment(8, 0, struct.pack('<I', 513)), 'unknown control': control(b'\x07'),
                           'two welcomes': control(welcome) + control(welcome, 1)}.items():
            with self.subTest(name):
                me = self.meet(friend)
                me.send(me.sealed(body))
                friend.wait('STATE', state=C['ILN_IDLE'], reason=C['ILN_BAD_DATA'], timeout=3)
        me = self.meet(friend)
        me.send(me.sealed(control(welcome)))
        self.assertEqual(friend.wait('PEER_IN')['rights'], 3)
        me.send(me.sealed(segment(1, 0, struct.pack('<I', 2) + b'ok')))
        self.assertEqual(friend.wait('MESSAGE')['data'], b'ok')


if __name__ == '__main__':
    unittest.main()
