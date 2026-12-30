"""One game's side of the co-op online tests: the co-op test DLL beside a network DLL, driven through FP-01's handler."""
from __future__ import annotations

import ctypes
import json
import queue
import struct
import sys
import threading
import time

import net_api
import own_clipboard
from coop_native_support import SCHEMA as S, Bridge

OP, CTX = S.enums['op'], ctypes.c_ubyte * 0x100


def text(data: bytes) -> str:
    return data.split(b'\0')[0].decode('latin-1')


class Game:
    def __init__(self, options: dict):
        self.net, self.steam, self.worst = None, None, 0.0
        if options.get('steam'):
            self.steam = ctypes.CDLL(options['steam'])
            section = options.get('section', f'coop-online-{time.time_ns()}')
            assert self.steam.standin_open(section.encode(), options.get('user', 0), 2)
            self.steam_name(options['steam_name'])
        if options.get('net'):
            self.net = net_api.Net(options['net'])
            if options.get('port'):
                net_api.stay_on_this_pc(self.net, options['port'], [])
            if options.get('speed'):
                net_api.run_clock(self.net, options['speed'])
        own_clipboard.leave_the_desktop()
        self.dll = ctypes.WinDLL(options['coop'])
        self.bridge = Bridge(self.dll)
        self.dll.ILCT_LogCapture(1)
        self.dll.ILCT_OnlineForceReady(options.get('ready', 1))
        self.dll.ILCT_OnlineForceWorld(options.get('in_a_world', 1))
        self.dll.ILCT_OnlineForceField(options.get('field', 1))
        if options.get('local'):
            record = bytearray(S.defaults())
            S.encode('ilc_settings', {'header': S.header('SETTINGS', len(record), 1), 'network_mode': 1}, record)
            assert self.bridge.call(OP['SET_SETTINGS'], bytes(record))[0] > 0
            assert self.bridge.call(OP['TEST_SAFE_POINT'])[0] > 0

    def steam_name(self, name: str):
        if self.steam:
            self.steam.standin_name(name.encode())

    def play(self, *with_pad: int) -> int:
        """Runs the seats and their steering on the world, and moves the guests' bodies the way they are steered."""
        from coop_online_host import Seats
        self.seats = Seats(self.dll, self.place, with_pad)
        return 0

    def seat(self, seat: int) -> dict:
        return self.seats.show(seat)

    def tick(self):
        if getattr(self, 'seats', None):
            self.seats.beat()
        if self.steam:
            self.steam.standin_run()
        began = time.perf_counter()
        self.dll.ILCT_FocusCall(1, CTX(), 1)
        self.worst = max(self.worst, time.perf_counter() - began)

    def worst_tick(self) -> float:
        return self.worst

    def open(self, action, route, code, address='') -> int:
        """HOST or CONNECT with a code of the test's, without the clipboard. A frame runs before the answer."""
        result = self.dll.ILCT_OnlineOpen(S.e('online_action', action), S.e('online_route', route), code.encode('latin-1'),
                                          address.encode('latin-1'))
        self.tick()
        return result

    def command(self, action, route='NONE', peer=0, accept=0, rights=0) -> int:
        size = S.size('ilc_online_command')
        record = {'header': S.header('ONLINE_COMMAND', size), 'action': S.e('online_action', action), 'route': S.e('online_route', route),
                  'accept': accept, 'rights': rights, 'peer': peer}
        return self.bridge.call(OP['ONLINE_COMMAND'], bytes(S.encode('ilc_online_command', record)))[0]

    def status(self) -> dict:
        code, out = self.bridge.call(OP['GET_ONLINE'])
        assert code == S.size('ilc_online'), code
        s = S.decode('ilc_online', out)
        names = {v: k for k, v in S.enums['online_state'].items()}
        reasons = {v: k for k, v in S.enums['online_reason'].items()}
        routes = {v: k for k, v in S.enums['online_route'].items()}
        peers = [{**p, 'name': text(p['name'])} for p in s['peers'][:s['peer_count']]]
        for p in peers:
            del p['reserved']
        return {'state': names[s['state']], 'reason': reasons[s['reason']], 'route': routes[s['route']], 'text': text(s['text']),
                'ready': s['ready'], 'returning': s['returning'], 'rights': s['rights'], 'notice': s['notice'],
                'available': s['available'], 'asks': s['asks_peer'], 'asks_name': text(s['asks_name']), 'asks_count': s['asks_count'], 'peers': peers}

    def module_data_holds(self, secret: str) -> bool:
        """The co-op DLL's own writable sections only: no stack, no heap, no clipboard."""
        base = self.dll._handle
        pe = base + struct.unpack('<I', ctypes.string_at(base + 0x3C, 4))[0]
        count, optional = struct.unpack('<H12xH', ctypes.string_at(pe + 6, 16))
        for i in range(count):
            head = ctypes.string_at(pe + 24 + optional + i * 40, 40)
            size, rva = struct.unpack_from('<II', head, 8)
            if struct.unpack_from('<I', head, 36)[0] & 0x80000000 and secret.encode() in ctypes.string_at(base + rva, size):
                return True
        return False

    def call(self, name: str, *numbers) -> int:
        return getattr(self.dll, name)(*numbers)

    def two_hooks(self) -> list[int]:
        """Steps the UI tick takes: right after a main loop pass, 150 ms later twice, and after the next main loop pass."""
        steps, ui_tick, out = self.dll.ILCT_OnlineSteps, lambda: self.dll.ILCT_OnlineStep(1), []
        for wait, times in ((0, 1), (0.15, 2), (0, 1)):
            if wait == 0:
                self.tick()
            time.sleep(wait)
            before = steps()
            for _ in range(times):
                ui_tick()
            out.append(steps() - before)
        return out

    def frames(self, seconds: float) -> dict:
        """Runs the frames of a host that lets everybody in; counts them from the first friend on."""
        costs, polls, most, came = [], self.dll.ILCT_OnlinePolls, 0, False
        end = time.time() + seconds
        while time.time() < end:
            before, began = polls(), time.perf_counter()
            self.dll.ILCT_FocusCall(1, CTX(), 1)
            cost = time.perf_counter() - began
            most = max(most, polls() - before)
            s = self.status()
            if s['asks']:
                self.command('ANSWER', peer=s['asks'], accept=1)
            came = came or bool(s['peers'])
            if came:
                costs.append(cost * 1000)
            time.sleep(max(0, 0.016 - cost))
        costs.sort()
        return {'frames': len(costs), 'median': costs[len(costs) // 2], 'p95': costs[int(len(costs) * 0.95)], 'max': costs[-1], 'polls': most,
                'state': s['state'], 'inside': len(s['peers']), 'text': s['text']}

    def lose_lobby(self) -> list:
        """Each state and text on the way from a lost Steam lobby back to an open game."""
        out, end = [], time.time() + 10
        self.steam.standin_lose_lobby(1)
        while time.time() < end:
            self.tick()
            s = self.status()
            if out[-1:] != [[s['state'], s['text']]]:
                out.append([s['state'], s['text']])
                if len(out) > 1 and s['state'] == 'HOSTING':
                    break
            time.sleep(0.002)
        return out

    def log_lines(self, now: int, field: int = 1, on: int = 1) -> list[str]:
        """The battle log's lines after one co-op beat at this time."""
        import test_coop_hud_battle_log as log
        d = log.declare(self.dll)
        if not hasattr(self, 'view'):
            self.view = log.View()
            d.ILCT_BlReset()
        d.ILCT_BlConfigure(on, 0, 0, 0, 1)
        d.ILCT_BlStep(ctypes.byref(log.tdrv.snapshot(epoch=log.EPOCH, sampled=now)), now, ctypes.byref(self.view))
        d.ILCT_OnlineForceField(field)
        d.ILCT_OnlineTellQuestions.argtypes = [ctypes.c_uint64]
        d.ILCT_OnlineTellQuestions(now)
        lines = (log.Line * log.HISTORY)()
        return [log.text(d, lines[k]) for k in range(d.ILCT_BlModelLines(lines, log.HISTORY))]

    def phase(self, phase: int) -> None:
        """A session record of its own instead of the forced answers."""
        from coop_session_support import Record
        record = Record()
        record.phase = phase
        self.dll.ILCT_IxSessionPublish(ctypes.byref(record))

    def bench(self, passes: int) -> float:
        """Nanoseconds one main loop pass spends in FP-01's handler."""
        self.dll.ILCT_FocusBench.restype = ctypes.c_uint64
        return self.dll.ILCT_FocusBench(passes) / passes

    def scene(self) -> dict:
        from coop_online_world import scene
        return scene(self.dll)

    def hits(self) -> list:
        from coop_online_world import hits
        return hits(self.dll)

    def came(self) -> dict:
        from coop_online_world import world
        return world(self.dll)

    def world(self, name: str = '', *args, **how):
        """Without a name: gives this game a world. Else a call to it."""
        from coop_online_world import World
        if not name:
            self.place = World(self.dll, **how)
            return 0
        return getattr(self.place, name)(*args, **how)

    def hooks(self) -> int:
        from coop_online_world import open_hooks
        return open_hooks(self.dll)

    def log(self) -> str:
        self.dll.ILCT_OnlineLog()
        self.dll.ILCT_LogDrain()
        out, lines = ctypes.create_string_buffer(16384), ctypes.c_uint32()
        n = self.dll.ILCT_LogCaptured(out, 16384, ctypes.byref(lines))
        return out.raw[:n].replace(b'\0', b'\n').decode('latin-1')


def main() -> None:
    options = json.loads(sys.argv[1])
    game = Game(options)
    orders: queue.Queue = queue.Queue()

    def read():
        for line in sys.stdin:
            orders.put(json.loads(line))
        orders.put(None)

    threading.Thread(target=read, daemon=True).start()
    while True:
        while not orders.empty():
            order = orders.get()
            if order is None:
                game.dll.ILCT_OnlineShutDown()
                return
            name, args, how = order['do'], order.get('args', []), order.get('how', {})
            if name == 'stall':
                time.sleep(args[0])
                answer = 0
            elif name == 'awake':
                answer = game.dll.ILCT_OnlineAwake()
            elif name == 'ready':
                answer = game.dll.ILCT_OnlineForceReady(args[0])
            elif name == 'shut_down':
                start = time.perf_counter()
                game.dll.ILCT_OnlineShutDown()
                answer = time.perf_counter() - start
            elif name in ('write', 'read', 'hold', 'promise', 'private_marks'):
                answer = getattr(own_clipboard, name)(*args)
            else:
                answer = getattr(game, name)(*args, **how)
            print(json.dumps(answer), flush=True)
        game.tick()
        time.sleep(options.get('tick', 0.004))


if __name__ == '__main__':
    main()
