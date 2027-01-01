"""The host's world under the host's main menu: one step of it, what stops it, and the scripts that wait for the page to close."""
from __future__ import annotations

import ctypes
import struct
import unittest

import test_coop_patch_engine as pe
from coop_native_support import native_test
from coop_online_world import World

MODE, PAGE_ID, PAGE_UP, REASONS = 0x2064AD3, 0x2092730, 0x2092734, 0x1FD46D4
LOGIC, AT_60, TICKS = 0x1DFE0C0, 0x1F82E38, 0x1F3DA18
REBUILD, RELOAD, SAVE, NEXT_AREA, PRESENTATION, REQUESTS, PARTY_TASK = 0x2ADD930, 0x2EBF3E0, 0x2CA99B0, 0x1EED064, 0x22C2160, 0x22C83E8, 0x2EBF400
PLACES, MANAGER = 0x22C25B0, 0x209BE80
RESUME, ORIGINAL = 1, 0
STACK, WAITS = 0x280, 0x15
NAMES = ['tick', 'map', 'bodies', 'screen', 'let_go', 'pauses', 'keys', 'doors', 'motions', 'effects', 'lines', 'bags', 'numbers', 'swap', 'body', 'place', 'facing']
STEP = ['let_go', 'keys', 'pauses', 'tick', 'doors', 'motions', 'effects', 'lines', 'bags', 'numbers']
u64, i32, F = ctypes.c_uint64, ctypes.c_int32, ctypes.c_float
KINDS = dict(tick=(i32, i32, i32), map=(ctypes.c_uint8,), bodies=(ctypes.c_uint8,), screen=(ctypes.c_uint8,), let_go=(None, i32, i32), lines=(None, u64), bags=(None, u64),
             swap=(None, u64), body=(u64, ctypes.c_uint8), place=(None, u64, *[ctypes.POINTER(F)] * 3), facing=(F, u64))


@native_test
class PageTest(unittest.TestCase):
    def setUp(self):
        self.twin = pe.Twin.get()
        self.d = self.twin.dll
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.world = World(self.d)
        self.base = self.world.image.base
        self.d.ILCT_PageAttach(u64(self.base))
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        for at, value in ((PAGE_ID, 2), (PAGE_UP, 1), (REASONS, 1 << 13), (LOGIC, 1), (AT_60, 1), (TICKS, 1), (REBUILD, 0), (RELOAD, 0), (SAVE, 0), (NEXT_AREA, -1),
                          (PRESENTATION, 0), (REQUESTS, 0), (PARTY_TASK, 0), (PARTY_TASK + 4, 0), (0x22C8008, 0), (0x22C25A0, 1)):
            self.put(at, value)
        self.world.image.put_global(MODE, b'\3')
        self.world.image.put_global(MANAGER, struct.pack('<Q', 0x10000))
        self.calls, self.seen, self.answer = [], [], dict(map=0, bodies=0, screen=0)
        self.during = lambda: None
        fakes = [ctypes.CFUNCTYPE(*KINDS.get(n, (None,)))(self.fake(n)) for n in NAMES]
        self.table = (ctypes.c_void_p * len(fakes))(*[ctypes.cast(f, ctypes.c_void_p).value for f in fakes])
        self.fakes = fakes
        self.d.ILCT_PageCalls(self.table)
        self.addCleanup(self.d.ILCT_PageCalls, None)
        self.addCleanup(self.d.ILCT_PageFrame, 0)
        self.d.ILCT_PageFrame(1)

    def put(self, at: int, value: int):
        self.world.image.put_global(at, struct.pack('<i', value))

    def get(self, at: int) -> int:
        return struct.unpack('<i', ctypes.string_at(self.world.image.va(at), 4))[0]

    def mode(self) -> int:
        return ctypes.string_at(self.world.image.va(MODE), 1)[0]

    def fake(self, name: str):
        def called(*args):
            if name in self.answer:
                return self.answer[name]
            self.calls.append(name)
            self.seen.append((self.mode(), self.get(LOGIC), self.get(TICKS), self.d.ILCT_ModeShown(self.mode())))
            if name == 'tick':
                self.during()
                return 7
            if name == 'let_go':
                self.put(REASONS, 0)
            if name == 'body':
                return self.world.names[1].actor
            if name == 'place':
                for k, p in enumerate(args[1:]):
                    p[0] = 10.0 + k
            return 0.5 if name == 'facing' else 0
        return called

    def tick(self) -> int:
        self.calls.clear()
        self.seen.clear()
        return self.d.ILCT_PageTick()

    def test_a_step(self):
        self.assertEqual(self.tick(), RESUME)
        self.assertEqual([c for c in self.calls if c not in ('body', 'swap')], STEP, 'every part once, the loot marks among them')
        self.assertEqual(set(self.seen), {(2, 0, 1, 3)}, "the game reads the field's mode, the overlay the page's")
        self.assertEqual((self.mode(), self.get(LOGIC), self.get(TICKS)), (3, 1, 1), 'everything as the menu left it')
        self.assertEqual((self.tick(), self.calls[:2]), (RESUME, ['pauses', 'tick']), 'the pause is let go once')

    def test_half_as_many_steps_at_30(self):
        self.put(AT_60, 0)
        self.assertEqual([self.tick() for _ in range(6)], [ORIGINAL, RESUME] * 3)
        self.assertEqual({s[:3] for s in self.seen}, {(2, 1, 2)})

    def test_what_stops_it(self):
        for at, bad, good in ((PAGE_ID, 6, 2), (PAGE_UP, 0, 1), (REBUILD, 1, 0), (RELOAD, 1, 0), (SAVE, 1, 0), (NEXT_AREA, 5, -1), (PRESENTATION, 5, 0), (REQUESTS, 0x100, 0),
                              (PARTY_TASK, 1, 0)):
            self.put(at, bad)
            self.assertEqual((self.tick(), self.calls, self.mode()), (ORIGINAL, [], 3), hex(at))
            self.put(at, good)
        self.answer['map'] = 1
        self.assertEqual(self.tick(), ORIGINAL, 'the map is not ready')
        self.answer['map'] = 0
        self.d.ILCT_PageFrame(0)
        self.assertEqual(self.tick(), ORIGINAL, 'nobody else is here')
        self.d.ILCT_PageFrame(1)
        self.assertEqual(self.tick(), RESUME)

    def test_the_battle_clock_of_a_friend(self):
        self.d.ILCT_ClockAsked.restype = u64
        self.d.ILCT_WorldRunsAttach(u64(self.base))
        self.assertEqual([self.d.ILCT_ClockAsked(on) for on in (0, 1)], [0, self.world.image.va(0x3EB9A9)], 'the eight timers stay')

    def test_the_step_ends_something(self):
        self.during = lambda: self.world.image.put_global(MODE, b'\4')
        self.assertEqual((self.tick(), self.mode(), self.calls[-1]), (RESUME, 4, 'tick'), 'another mode was asked for: it stays, and nothing moves after it')
        self.world.image.put_global(MODE, b'\3')
        self.during = lambda: self.put(NEXT_AREA, 9)
        self.assertEqual((self.tick(), self.mode(), self.calls[-1]), (RESUME, 3, 'tick'))

    def test_places_at_closing(self):
        row = struct.pack('<4B12x4f4f', 0, 0, 0, 0, 1, 2, 3, 1, 9, 0, 0, 0)
        self.world.image.put_global(PLACES, row + b'\xFF' * 0x90)
        actor = self.world.names[1].actor
        thing = self.world.image.alloc(0x100)
        ctypes.memset(thing + 3, 1 << 5, 1)
        ctypes.memmove(actor + 0x10, struct.pack('<Q', thing), 8)
        ctypes.memset(actor, ctypes.string_at(actor, 1)[0] | 8, 1)
        place = lambda: struct.unpack('<5f', ctypes.string_at(self.world.image.va(PLACES + 0x10), 20))
        self.assertEqual((self.d.ILCT_PageCloses(), place()), (ORIGINAL, (1, 2, 3, 1, 9)), 'the world stood: nothing to bring up to date')
        self.tick()
        self.assertEqual((self.d.ILCT_PageCloses(), place()), (ORIGINAL, (10, 11, 12, 1, 0.5)))

    def command(self, word: int, values: bytes, waits: int, in_step: int = 1, owner: int = 0) -> tuple:
        """What the machine does, the command's state byte, and the values on the stack afterwards."""
        ctypes.memmove(self.stack, values.ljust(STACK, b'\0'), STACK)
        ctypes.memset(self.state + WAITS, waits, 1)
        ctypes.memset(self.owner + WAITS, owner, 1)
        done = self.d.ILCT_ScriptCommand(u64(self.owner), u64(self.stack), word, u64(self.state), in_step)
        return done, ctypes.string_at(self.state + WAITS, 1)[0], ctypes.string_at(self.stack, STACK).rstrip(b'\0')

    def test_commands_wait_with_their_values(self):
        self.stack, self.state, self.owner = (self.world.image.alloc(n) for n in (STACK, 0x40, 0x40))
        self.assertEqual(self.tick(), RESUME)
        fade, walk = 0x0B6, 0x001
        self.assertEqual(self.command(walk, b'own', 0), (ORIGINAL, 0, b'own'), 'others go on')
        self.assertEqual(self.command(fade, b'own', 0, owner=3), (ORIGINAL, 0, b'own'), "the page's own scripts go on")
        self.assertEqual(self.command(fade, b'values', 0), (RESUME, 1, b'values'))
        self.assertEqual(self.command(fade, b'', 1), (RESUME, 1, b''), 'asked again, the stack empty as the machine leaves it')
        self.assertEqual(self.command(fade, b'', 1, in_step=0), (ORIGINAL, 0, b'values'), 'the page is closed: it starts with what it was given')
        self.assertEqual(self.command(fade, b'', 1, in_step=0), (ORIGINAL, 1, b''), 'once')
        self.assertEqual(self.command(fade, b'values', 0), (RESUME, 1, b'values'))
        self.assertEqual(self.command(fade, b'new', 0, in_step=0), (ORIGINAL, 0, b'new'), 'another script has the place now')


if __name__ == '__main__':
    unittest.main()
