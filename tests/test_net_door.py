from __future__ import annotations

import ctypes
import os
import struct
import time
import unittest

import net_api
from net_api import C
from net_support import CAN_BUILD, Line, Stranger
from test_net_greedy import RoomCase


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class DoorTest(RoomCase):
    """What somebody without the password can do to those who have it."""

    def asks(self) -> list[dict]:
        return self.room.of(0, 'ASKS')

    def outsiders(self, count: int, rate: float):
        """Greets with the public tag, new nonces and no password, from this many ports."""
        room, crowd = self.room, []
        tag = room.stranger().tag
        for _ in range(count):
            crowd.append(Stranger(room.port, keys=(tag, bytes(32))))
            room.strangers.append(crowd[-1])
        state = {'sent': 0, 'began': time.time()}

        def push():
            while state['sent'] < (time.time() - state['began']) * rate:
                outsider = crowd[state['sent'] % count]
                outsider.nonce = os.urandom(16)
                outsider.send(outsider.hello())
                state['sent'] += 1
        return push

    def test_a_crowd_of_greetings_does_not_keep_a_friend_out(self):
        room = self.room
        room.game(), room.game()
        room.host()
        for count, rate in ((1, 300), (1, 1500), (60, 1500)):
            with self.subTest(ports=count, rate=rate):
                push = self.outsiders(count, rate)
                room.run(each=push, seconds=0.3, tick=0.016)
                room.connect(1)
                began = time.time()
                asks = room.run(lambda i, e: i == 0 and e['kind'] == 'ASKS', each=push, seconds=8, tick=0.016)
                self.assertTrue(asks)
                print(f'\n{count} ports, {rate} greetings a second: asked after {time.time() - began:.2f} s')
                room.games[0].answer(asks['peer'], 1, 0)
                self.assertTrue(room.run(lambda i, e: i == 1 and e['kind'] == 'PEER_IN', each=push, tick=0.016))
                room.games[1].close()
                room.run(seconds=0.2)

    def test_a_full_door_still_has_room_for_another_address(self):
        room = self.room
        # A slow clock widens the share of the frame, which the test's own address book would use up.
        room.game(masks=True, speed=0.1)
        room.host()
        friend, push = room.stranger(1), self.outsiders(300, 3000)
        room.run(each=push, seconds=0.5, tick=0.016)
        for _ in range(5):
            friend.nonce = os.urandom(16)
            friend.send(friend.hello())
            room.run(each=push, seconds=0.15, tick=0.016)
            answer = friend.receive(0)
            self.assertTrue(answer)
        friend.send(friend.proof(answer))
        self.assertTrue(room.run(lambda i, e: e['kind'] == 'ASKS', each=push, seconds=0.2, tick=0.016))

    def test_unknown_tags_cost_a_friend_nothing(self):
        room = self.room
        room.game(), room.game()
        room.host()
        room.join(1)
        for i in range(6):
            stranger = Stranger(room.port, keys=(bytes([i + 1]) * 16, bytes(32)))
            room.strangers.append(stranger)
            stranger.send(stranger.hello(direct=i % 2))
        room.run(seconds=0.2)
        room.games[1].close()
        room.join(1)

    def test_failed_proofs_are_told_three_times_and_a_right_one_always_counts(self):
        room = self.room
        room.game()
        room.host()
        right = room.stranger()
        for i in range(5):
            outsider = Stranger(room.port, keys=(right.tag, bytes(32)))
            room.strangers.append(outsider)
            self.assertTrue(room.greet(outsider, check=False))
            room.run(seconds=0.1)
            self.assertEqual(outsider.receive(0.05)[:5], b'ILN1\x03' if i < 3 else b'')
        self.assertEqual(self.asks(), [])
        self.assertTrue(room.greet(right))
        self.assertTrue(room.run(lambda i, e: e['kind'] == 'ASKS', seconds=2))

    def test_a_proof_works_once(self):
        room = self.room
        room.game()
        room.host()
        stranger = room.stranger()
        stranger.send(stranger.hello())
        room.run(seconds=0.05)
        proof = stranger.proof(stranger.receive())
        stranger.send(proof)
        room.run(lambda i, e: e['kind'] == 'ASKS')
        stranger.send(stranger.sealed(bytes(65), kind=0xD2))
        room.run(lambda i, e: e['kind'] == 'PEER_OUT')
        for _ in range(3):
            stranger.send(proof)
        room.run(seconds=0.3)
        self.assertEqual(len(self.asks()), 1)

    def test_an_old_challenge_expires_and_a_fresh_one_survives_a_crowd(self):
        room = self.room
        room.game(speed=10, masks=True)
        room.host()
        late, fresh = room.stranger(1), room.stranger(2)
        for stranger in (late, fresh):
            stranger.send(stranger.hello())
        room.run(seconds=0.1)
        proofs = [s.proof(s.receive()) for s in (late, fresh)]
        room.run(each=self.outsiders(1, 200), seconds=0.6)
        fresh.send(proofs[1])
        self.assertTrue(room.run(lambda i, e: e['kind'] == 'ASKS', seconds=1))
        room.run(seconds=1.6)
        late.send(proofs[0])
        self.assertIsNone(room.run(lambda i, e: e['kind'] == 'ASKS', seconds=0.5))

    def test_a_forged_no_does_not_end_a_join(self):
        room = self.room
        room.game(), room.game()
        room.host()
        line = Line(room.port)
        self.addCleanup(line.close)
        told = []

        def lie(data, to_host):
            if to_host and data[:5] == b'ILN1\x01' and len(told) < 3:
                told.append(1)
                line.front.sendto(b'ILN1\x03' + data[22:38], next(iter(line.back)))
                return False
            return True
        line.passes = lie
        room.connect(1, port=line.front.getsockname()[1])
        self.assertTrue(room.run(lambda i, e: i == 0 and e['kind'] == 'ASKS'))
        self.assertEqual(len(told), 3)

    def test_a_no_from_somewhere_else_is_not_heard(self):
        room = self.room
        room.game(speed=20)
        line, foreign = Line(room.port), Line.socket()
        self.addCleanup(line.close)
        self.addCleanup(foreign.close)

        def lie(data, to_host):
            if to_host:
                foreign.sendto(b'ILN1\x03' + data[22:38], next(iter(line.back)))
            return False
        line.passes = lie
        room.connect(0, port=line.front.getsockname()[1])
        self.assertEqual(room.run(lambda i, e: e['kind'] == 'ERROR')['reason'], C['ILN_NOT_FOUND'])

    def test_a_proof_without_an_answer_leads_to_a_new_greeting(self):
        room = self.room
        room.game(), room.game(speed=5)
        room.host()
        line = Line(room.port)
        self.addCleanup(line.close)
        nonces = []

        def swallow(data, to_host):
            if to_host and data[:5] == b'ILN1\x04':
                if data[5:21] not in nonces:
                    nonces.append(data[5:21])
                return len(nonces) > 2
            return True
        line.passes = swallow
        room.connect(1, port=line.front.getsockname()[1])
        self.assertTrue(room.run(lambda i, e: i == 0 and e['kind'] == 'ASKS'))
        self.assertEqual(len(nonces), 3)


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class QuestionTest(RoomCase):
    """What somebody with the right password can do to the host who has to answer."""

    def asks(self) -> list[dict]:
        return self.room.of(0, 'ASKS')

    def ask(self, address: int, seconds: float = 0.03) -> Stranger:
        stranger = self.room.stranger(address)
        self.assertTrue(self.room.greet(stranger))
        self.room.run(seconds=seconds)
        return stranger

    def told(self, stranger: Stranger) -> int:
        """The reason the host gave, 0 when it gave none."""
        while packet := stranger.receive(0.02):
            if packet[0] == 0xD2:
                return stranger.opened(packet)[0]
        return 0

    def refuse(self):
        self.assertEqual(self.room.games[0].answer(self.asks()[-1]['peer'], 0, 0), 0)

    def test_one_open_question_per_address(self):
        room = self.room
        room.game(masks=True)
        room.host()
        for _ in range(4):
            self.ask(1)
        self.assertEqual(len(self.asks()), 1)
        self.ask(2)
        self.ask(3)
        self.assertEqual(len(self.asks()), 3)

    def test_on_the_local_route_every_port_is_somebody(self):
        room = self.room
        room.game()
        room.host(route=C['ILN_ROUTE_LOCAL'])
        for _ in range(3):
            self.ask(0)
        self.assertEqual(len(self.asks()), 3)

    def test_a_question_nobody_stands_behind_makes_room(self):
        room = self.room
        room.game(speed=10, masks=True)
        room.host()
        self.ask(1)
        room.run(seconds=0.5)
        self.ask(1)
        self.assertEqual(len(self.asks()), 2)

    def test_the_same_friend_asking_again_is_no_new_question(self):
        room = self.room
        room.game(masks=True)
        room.host()
        friend = self.ask(1)
        friend.nonce = os.urandom(16)
        while friend.receive(0):
            pass
        self.assertTrue(room.greet(friend))
        room.run(seconds=0.05)
        self.assertEqual(len(self.asks()), 1)
        self.assertEqual(room.of(0, 'PEER_OUT'), [])
        room.games[0].answer(self.asks()[0]['peer'], 1, 5)
        friend.nonce = os.urandom(16)
        while friend.receive(0):
            pass
        self.assertTrue(room.greet(friend))
        room.run(seconds=0.05)
        self.assertEqual((len(self.asks()), len(room.of(0, 'PEER_IN')), room.of(0, 'PEER_OUT')), (1, 1, []))
        welcome = [friend.opened(p) for p in iter(lambda: friend.receive(0.05), b'') if p[0] == 0xD1]
        self.assertTrue(any(b'\x01\x05\0\0\0' in body for body in welcome if body))

    def test_after_a_refusal_the_next_question_waits_longer_each_time(self):
        room = self.room
        room.game(speed=20, masks=True)
        room.host()
        self.ask(1)
        times = []
        while len(times) < 4:
            self.refuse()
            began, before = time.time(), len(self.asks())
            while len(self.asks()) == before:
                stranger = self.ask(1, 0.05)
                if len(self.asks()) == before:
                    self.assertEqual(self.told(stranger), C['ILN_REFUSED'])
                self.assertLess(time.time() - began, 6)
            times.append((time.time() - began) * 20)
        for waited, least in zip(times, (10, 30, 60, 60)):
            self.assertGreater(waited, least - 1)
            self.assertLess(waited, least + 12)
        self.ask(2)
        self.assertEqual(len(self.asks()), 6)

    def test_asking_and_leaving_over_and_over_counts_as_refused(self):
        room = self.room
        room.game(masks=True)
        room.host()
        for _ in range(10):
            stranger = self.ask(1)
            stranger.send(stranger.sealed(bytes(65), kind=0xD2))
            room.run(seconds=0.02)
        self.assertEqual(len(self.asks()), 3)

    def test_a_kicked_address_stays_out_until_the_next_game(self):
        room = self.room
        room.game(speed=20, masks=True)
        room.host()
        _, peer = room.enter(1)
        room.games[0].kick(peer)
        for _ in range(4):
            self.assertEqual(self.told(self.ask(1, 0.05)), C['ILN_KICKED'])
            room.run(seconds=1)
        self.assertEqual(len(self.asks()), 1)
        self.ask(2)
        self.assertEqual(len(self.asks()), 2)
        room.games[0].close()
        room.host()
        self.ask(1)
        self.assertEqual(len(self.asks()), 3)

    def test_a_friend_kicked_while_away_stays_out(self):
        room = self.room
        room.game(speed=20, masks=True)
        room.host()
        _, peer = room.enter(1)
        self.assertEqual(room.run(lambda i, e: e['kind'] == 'PEER_OUT', seconds=3)['reason'], C['ILN_LOST'])
        self.assertEqual(room.games[0].kick(peer), 0)
        self.assertEqual(self.told(self.ask(1, 0.05)), C['ILN_KICKED'])


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class AdapterTest(RoomCase):
    def test_a_search_reaches_every_adapter(self):
        def make(real):
            def control(s, code, given, given_len, out, size, done, *rest):
                if code != 0x4004747F:
                    return real(s, code, given, given_len, out, size, done, *rest)
                if size < len(adapters) * 76:
                    ctypes.windll.ws2_32.WSASetLastError(10014)
                    return -1
                for i, host in enumerate(adapters):
                    # flags, address, broadcast address, mask
                    record = struct.pack('<I', 1) + b''.join(struct.pack('<HH4s16x', 2, 0, bytes(part)) for part in
                                                             ((10, host, 0, 5), (255, 255, 255, 255), (255, 255, 255, 0)))
                    ctypes.memmove(out + i * 76, record, 76)
                ctypes.c_uint32.from_address(done).value = len(adapters) * 76
                return 0
            return control

        p, u32 = ctypes.c_void_p, ctypes.c_uint32
        for count in (3, 40, 64):
            adapters = list(range(1, count + 1))
            net, sent = self.room.game(), []
            net_api.stay_on_this_pc(net, self.room.port, sent)
            net.patch('WSAIoctl', ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_size_t, u32, p, u32, p, u32, p, p, p), make)
            self.assertEqual(net.connect(C['ILN_ROUTE_LAN'], b'pw', b'name', b'build', None), 0)
            end = time.time() + 1
            while time.time() < end:
                net.events()
                time.sleep(0.01)
            self.assertEqual(set(sent), {0xFFFFFFFF, *[10 << 24 | host << 16 | 255 for host in adapters]})
            net.close()


if __name__ == '__main__':
    unittest.main()
