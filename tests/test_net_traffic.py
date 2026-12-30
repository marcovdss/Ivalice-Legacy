from __future__ import annotations

import hashlib
import shutil
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

from net_api import C
from net_support import CAN_BUILD, PASSWORD, Peer, module_path, stretched
from test_net_join import NetCase, join

BAD_LINE = {'loss': 0.1, 'double': 0.05, 'late': 0.03}


def numbers(events, stream):
    return [int.from_bytes(e['data'][:4], 'little') for e in events if e['stream'] == stream]


@unittest.skipUnless(CAN_BUILD, 'needs the pinned compiler')
class TrafficTest(NetCase):
    def pair(self, **faults):
        line = self.line(**faults)
        host, friend = self.peer(patch_send=False), self.peer(patch_send=False)
        host.host()
        return line, host, friend, join(host, friend, line.address)

    def test_reliable_messages_arrive_once_and_in_order_on_a_bad_line(self):
        line, host, friend, peer = self.pair(**BAD_LINE, seed=11)
        for i in range(400):
            size = (i * 7919) % 3000
            self.assertEqual(host.do('send_big', peer, i % 8, f'a{i}', size), 0)
            if i % 4 == 0:
                self.assertEqual(friend.do('send_big', 0, 2, f'b{i}', size), 0)
        end = time.time() + 30
        while time.time() < end and (len(friend.messages()) < 400 or len(host.messages()) < 100):
            time.sleep(0.05)
        time.sleep(1)

        def shas(prefix, picks):
            return [hashlib.sha256(hashlib.shake_128(f'{prefix}{i}'.encode()).digest((i * 7919) % 3000)).hexdigest() for i in picks]

        for stream in range(8):
            self.assertEqual([e['sha'] for e in friend.messages() if e['stream'] == stream], shas('a', range(stream, 400, 8)))
        self.assertEqual([e['sha'] for e in host.messages()], shas('b', range(0, 400, 4)))
        self.assertGreater(line.counts['lost'], 20)
        self.assertGreater(line.counts['doubled'], 5)

    def test_one_megabyte_while_thirty_messages_a_second_flow(self):
        for name, faults in (('clean', {}), ('bad', {**BAD_LINE, 'seed': 5})):
            with self.subTest(line=name):
                Peer.close_all()
                line, host, friend, peer = self.pair(**faults)
                size = C['ILN_MESSAGE_MAX']
                host.do('flow', peer, 1, 1 / 30, 450, 200, 1)
                friend.do('flow', 0, 1, 1 / 30, 450, 120, 0)
                time.sleep(1)
                began = time.time()
                self.assertEqual(host.do('send_big', peer, 0, 'image', size), 0)
                big = friend.wait('MESSAGE', stream=0, timeout=14)
                self.assertEqual((big['size'], big['sha']), (size, hashlib.sha256(hashlib.shake_128(b'image').digest(size)).hexdigest()))
                time.sleep(max(0.0, began + 15 - time.time()))
                flow = [e for e in friend.messages() if e['stream'] == 1]
                self.assertEqual(numbers(flow, 1), list(range(1, 451)))
                during = [b['at'] - a['at'] for a, b in zip(flow, flow[1:]) if began <= b['at'] <= big['at']]
                loose = numbers(host.messages(), 1)
                self.assertEqual(loose, sorted(set(loose)))
                self.assertGreater(len(loose), 450 * (0.99 if name == 'clean' else 0.8))
                info = host.do('info')['peers'][0]
                self.assertEqual(info['queued'], 0)
                print(f'\n{name} line: 1 MB in {big["at"] - began:.2f} s, longest gap in the flow meanwhile {max(during) * 1000:.0f} ms, '
                      f'loose {len(loose)}/450, round trip {info["round_trip_ms"]} ms, loss {info["loss_permille"]} permille, {line.counts}')
                self.assertEqual(info['loss_permille'] > 30, name == 'bad')

    def test_unreliable_messages_never_step_back(self):
        _, host, friend, peer = self.pair(loss=0.1, double=0.1, late=0.12, seed=3)
        for stream in (0, 5):
            for i in range(150):
                host.send(i.to_bytes(4, 'little'), peer=peer, stream=stream, reliable=0)
        host.do('flow', peer, 2, 0.02, 150, 1100, 0)
        time.sleep(4)
        for stream in (0, 5, 2):
            got = numbers(friend.messages(), stream)
            self.assertEqual(got, sorted(set(got)))
            self.assertGreater(len(got), 5)

    def test_too_much_waiting_is_refused_and_nothing_is_cut(self):
        line, host, friend, peer = self.pair()
        line.cut = True
        answers = [host.do('send_big', peer, 0, f'm{i}', 1 << 20) for i in range(5)]
        self.assertEqual(answers, [0, 0, 0, C['ILN_E_BUSY'], C['ILN_E_BUSY']])
        self.assertEqual(host.do('send_big', peer, 0, 'x', (1 << 20) + 1), C['ILN_E_ARGUMENT'])
        self.assertEqual(host.send(b'.' * 1101, peer=peer, reliable=0), C['ILN_E_ARGUMENT'])
        self.assertEqual(host.send(b'.', peer=peer, stream=8), C['ILN_E_ARGUMENT'])
        line.cut = False
        for _ in range(3):
            self.assertEqual(friend.wait('MESSAGE', timeout=20)['size'], 1 << 20)

    def test_captured_packets_show_no_text(self):
        line, host, friend, peer = self.pair()
        secret = b'Balthier meets Fran at the aerodrome'
        host.send(secret * 20, peer=peer)
        host.send(secret, peer=peer, reliable=0)
        friend.send(secret * 3, peer=0)
        friend.wait('MESSAGE')
        host.wait('MESSAGE')
        host.do('kick', peer)
        friend.wait('PEER_OUT')
        wire = b'\n'.join(line.packets)
        self.assertGreater(len(line.packets), 8)
        tag, key = stretched(PASSWORD)
        self.assertIn(tag, wire)
        for hidden in (PASSWORD.encode(), PASSWORD.encode('utf-16-le'), key, key[:8], b'Friend One', b'Host One', b'legacy-0', secret[:8], secret[-8:]):
            self.assertNotIn(hidden, wire)

    def test_poll_time_with_three_friends(self):
        """30 messages a second each way per friend, then a 350 KB image to all three at once."""
        built, best = module_path(), {}
        # Other work on this PC only ever adds time, so the best of three runs counts.
        for _ in range(3):
            with tempfile.TemporaryDirectory(prefix='iln-bench-') as temp:
                copies = [shutil.copy(built, Path(temp) / f'game{i}.dll') for i in range(4)]
                out = subprocess.run([built.with_name('poll_bench.exe'), *copies], capture_output=True, text=True, timeout=60)
            print('\n' + out.stdout)
            self.assertEqual(out.returncode, 0)
            self.assertIn('joined 3', out.stdout)
            for line in out.stdout.splitlines():
                if ' mean ' in line:
                    name, _, value = line.split()[:3]
                    best[name] = min(best.get(name, 1e9), float(value))
        self.assertLess(best['playing'], 100)
        self.assertLess(best['three_images'], 250)
        self.assertLess(best['closed'], 1)


if __name__ == '__main__':
    unittest.main()
