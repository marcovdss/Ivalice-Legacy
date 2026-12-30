from __future__ import annotations

import os
import time
import unittest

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


if __name__ == '__main__':
    unittest.main()
