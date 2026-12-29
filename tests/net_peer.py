"""One game's side of the network tests: polls the module like a frame loop and takes orders as JSON lines."""
from __future__ import annotations

import base64
import hashlib
import json
import queue
import sys
import threading
import time

import net_api


def main() -> None:
    options = json.loads(sys.argv[1])
    if options.get('steam'):
        steam = net_api.ctypes.CDLL(options['steam'])
        steam.standin_open(options['section'].encode(), options['user'], options.get('delay', 2))
        steam.SteamClient.restype = steam.SteamAPI_ISteamClient_GetISteamNetworking.restype = net_api.ctypes.c_void_p
    net = net_api.Net(options['dll'])
    looked_up, sent_to = [], []
    if options.get('steam'):
        net.patch('GetProcAddress', net_api.LOOKUP, lambda real: lambda module, name: (looked_up.append(name.decode()), real(module, name))[1])
    if options.get('port'):
        net_api.stay_on_this_pc(net, options['port'], sent_to, options.get('patch_send', True))
    if options.get('speed'):
        net_api.run_clock(net, options['speed'])
    orders: queue.Queue = queue.Queue()

    def read():
        for line in sys.stdin:
            orders.put(json.loads(line))
        orders.put(None)

    threading.Thread(target=read, daemon=True).start()
    tick, seen, times, flow = options.get('tick', 0.016), [], [], None
    sleep_until = time.perf_counter()
    while True:
        while not orders.empty():
            order = orders.get()
            if order is None:
                net.close()
                return
            name, args = order['do'], order.get('args', [])
            if name == 'events':
                answer, seen = seen, []
            elif name == 'info':
                answer = net.info()
            elif name == 'send':
                peer, stream, data, reliable = args
                data = base64.b64decode(data)
                answer = net.send(peer, stream, data, len(data), reliable)
            elif name == 'send_big':
                peer, stream, seed, size = args
                data = hashlib.shake_128(seed.encode()).digest(size)
                answer = net.send(peer, stream, data, size, 1)
            elif name == 'flow':
                flow = dict(zip(('peer', 'stream', 'every', 'left', 'size', 'reliable'), args), count=0, due=time.perf_counter())
                answer = 0
            elif name == 'token':
                data = base64.b64decode(args[0])
                answer = net.token(data, len(data))
            elif name == 'times':
                answer, times = times, []
            elif name == 'stall':
                time.sleep(args[0])
                answer = 0
            elif name.startswith('standin_'):
                answer = getattr(steam, name)(*args)
            elif name == 'steam_send':
                ctypes = net_api.ctypes
                client = ctypes.c_void_p(steam.SteamClient())
                packets = ctypes.c_void_p(steam.SteamAPI_ISteamClient_GetISteamNetworking(client, 1, 1, b'SteamNetworking005'))
                answer = steam.SteamAPI_ISteamNetworking_SendP2PPacket(packets, ctypes.c_uint64(args[0]), args[1].encode(), len(args[1]), 0, 17) & 1
            elif name == 'looked_up':
                answer = looked_up
            elif name == 'sent_to':
                answer = sorted(set(sent_to))
            else:
                answer = getattr(net, name)(*[a.encode() if isinstance(a, str) else a for a in args])
            print(json.dumps(answer), flush=True)
        if flow and flow['left'] and time.perf_counter() >= flow['due']:
            flow['count'] += 1
            flow['left'] -= 1
            flow['due'] += flow['every']
            data = flow['count'].to_bytes(4, 'little').ljust(flow['size'], b'.')
            net.send(flow['peer'], flow['stream'], data, len(data), flow['reliable'])
        if options.get('steam'):
            steam.standin_run()
        # A game thread comes to the poll at full speed, not out of a sleep.
        while options.get('busy') and time.perf_counter() < sleep_until + options['busy']:
            pass
        before = time.perf_counter_ns()
        count = net.poll(net.buffer, 64)
        times.append(time.perf_counter_ns() - before)
        for i in range(count):
            e = net.buffer[i]
            data = net_api.ctypes.string_at(e.data, e.len) if e.len else b''
            record = {'kind': net_api.KINDS[e.kind], 'at': time.time(), 'size': len(data)}
            record.update({n: getattr(e, n) for n in ('peer', 'reason', 'state', 'rights', 'stream', 'reliable', 'returned')})
            record.update({n: getattr(e, n).decode() for n in ('text', 'host_build', 'friend_build')})
            record['data'] = base64.b64encode(data).decode() if len(data) <= 2048 else ''
            record['sha'] = hashlib.sha256(data).hexdigest()
            seen.append(record)
        sleep_until = max(sleep_until + tick, time.perf_counter() - tick)
        time.sleep(max(0.0, sleep_until - time.perf_counter()))


if __name__ == '__main__':
    main()
