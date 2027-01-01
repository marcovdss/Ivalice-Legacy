"""The host's world while the host is in the main menu or talks: one step of it, what stops it, and who stands still."""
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


class HostInAPage(unittest.TestCase):
    def setUp(self):
        self.twin = pe.Twin.get()
        self.d = self.twin.dll
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.world = World(self.d)
        self.base = self.world.image.base
        self.d.ILCT_PageAttach(u64(self.base))
        self.d.ILCT_WorldRunsAttach(u64(self.base))
        self.d.ILCT_TalkAttach(u64(self.base))
        self.d.ILCT_TalkPin()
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

    def command(self, word: int, values: bytes, waits: int, in_step: int = 1, owner: int = 0) -> tuple:
        """What the machine does, the command's state byte, and the values on the stack afterwards."""
        ctypes.memmove(self.stack, values.ljust(STACK, b'\0'), STACK)
        ctypes.memset(self.state + WAITS, waits, 1)
        ctypes.memset(self.owner + WAITS, owner, 1)
        done = self.d.ILCT_ScriptCommand(u64(self.owner), u64(self.stack), word, u64(self.state), in_step)
        return done, ctypes.string_at(self.state + WAITS, 1)[0], ctypes.string_at(self.stack, STACK).rstrip(b'\0')


@native_test
class PageTest(HostInAPage):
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


TALKS, LEADER, SLOTS, SETS, HELD, DIRTY = 0x2099DB4, 0x22C7FE0, 0x209A1F0, 0x2098E10, 0x1FD46D4, 0x1FD46D0
RUNS_A, RUNS_B, TALK, CONTROL_OFF, SKILL = 0x1FD4160, 0x1FD4400, 4, 0x11, 10
TAKES = {'entry': (0x110, 4), 'body': (0x174, 4), 'body2': (0x168, 4), 'body3': (0x15C, 4), 'brain': (0x54, 0xC), 'a': (0x4C, 0xC), 'b': (0x50, 0xC)}
PARTNER, FOE = 4, 5


@native_test
class TalkTest(HostInAPage):
    """Six entries: the party with its leader first, somebody the host talks to, a foe."""

    def setUp(self):
        super().setUp()
        img = self.world.image
        table = img.alloc(0x100)
        ctypes.memset(table, 6, 1)
        self.entries = [img.alloc(0x200) for _ in range(6)]
        self.bodies = [img.alloc(0x200) for _ in range(6)]
        self.actors = [img.alloc(0x1000) for _ in range(6)]
        for k, e in enumerate(self.entries):
            ctypes.memmove(table + 8 + 8 * k, struct.pack('<Q', e), 8)
            ctypes.memmove(e + 0x30, struct.pack('<Q', self.actors[k]), 8)
            ctypes.memmove(e + 0xC0, struct.pack('<Q', self.bodies[k]), 8)
        ctypes.memset(self.entries[PARTNER] + 0xB, 8, 1)
        for n in range(5):
            img.put_global(SETS + n * 0x288, bytes(0x288))
        img.put_global(SETS + 8, struct.pack('<Q', table))
        img.put_global(SETS + 0x10, bytes((1, 0, 0, 0, 1, 1, 1, 3)))
        img.put_global(SETS + 0x1D6, struct.pack('<H', 6))
        img.put_global(SLOTS, struct.pack('<4Q', *self.entries[:4]))
        img.put_global(RUNS_A, b'\xFF' * 0x550)
        img.put_global(DIRTY, b'\0\0')
        self.put(LEADER, 0x00100000)
        self.put(TALKS, 0)
        self.put(HELD, 0)
        img.put_global(MODE, b'\2')
        self.put(PAGE_UP, 0)
        self.stops = []
        self.stop_fns = [ctypes.CFUNCTYPE(None)(lambda n=n: self.stops.append(n)) for n in ('hold', 'idle')]
        self.d.ILCT_TalkStops(*self.stop_fns)
        self.addCleanup(self.d.ILCT_TalkStops, None, None)
        self.addCleanup(self.d.ILCT_TalkFrame, 0)
        self.d.ILCT_ClockGoesOn.restype = u64

    def words(self, k: int) -> dict:
        base = {'entry': self.entries[k], 'body': self.bodies[k], 'body2': self.bodies[k], 'body3': self.bodies[k]}
        out = {}
        for name, (at, behind) in TAKES.items():
            p = base.get(name, self.actors[k] + 0xED0) + at
            out[name] = (struct.unpack('<I', ctypes.string_at(p, 4))[0], struct.unpack('<I', ctypes.string_at(p + behind, 4))[0])
        return out

    def take(self, reason: int):
        """As the game: everybody is to stop."""
        self.put(HELD, self.get(HELD) | 1 << reason)
        self.world.image.put_global(RUNS_A + reason * 24, struct.pack('<Q', 0xF0000000))
        self.world.image.put_global(RUNS_B + reason * 24, struct.pack('<Q', 0))
        for k in range(6):
            base = {'entry': self.entries[k], 'body': self.bodies[k], 'body2': self.bodies[k], 'body3': self.bodies[k]}
            for name, (at, _) in TAKES.items():
                p = base.get(name, self.actors[k] + 0xED0) + at
                ctypes.memmove(p, struct.pack('<I', struct.unpack('<I', ctypes.string_at(p, 4))[0] | 1 << reason), 4)
        for e in self.entries[:4]:
            ctypes.memset(e + 9, 0x80, 1)

    def begin(self):
        self.d.ILCT_TalkFrame(1)
        self.put(TALKS, 1)
        self.take(TALK)
        self.calls.clear()
        self.d.ILCT_TalkFrame(1)

    def test_everybody_else_goes_on(self):
        self.begin()
        bit = 1 << TALK
        self.assertEqual(self.d.ILCT_TalkGoesOn(), 1)
        for k in range(6):
            self.assertEqual(set(self.words(k).values()), {(bit, 0)} if k in (0, PARTNER) else {(0, bit)}, k)
        self.assertEqual([ctypes.string_at(e + 9, 1)[0] for e in self.entries[:4]], [0x80, 0, 0, 0])
        self.assertEqual(self.calls, ['pauses'])
        self.d.ILCT_TalkFrame(1)
        self.assertEqual(self.calls, ['pauses'], 'once')
        self.take(CONTROL_OFF)
        self.d.ILCT_TalkFrame(1)
        self.assertEqual(self.words(FOE)['brain'][0], 0, 'a reason taken later too')
        self.assertEqual(self.calls, ['pauses'] * 2)

    def test_the_clock_goes_on_with_the_others(self):
        answer = ctypes.c_uint32()
        self.assertEqual((self.d.ILCT_ClockGoesOn(), self.d.ILCT_TalkReady(ctypes.byref(answer))), (0, ORIGINAL))
        self.begin()
        self.assertEqual(self.d.ILCT_ClockGoesOn(), self.world.image.va(0x3EB9F7))
        self.assertEqual((self.d.ILCT_TalkReady(ctypes.byref(answer)), answer.value), (RESUME, 1))
        self.put(HELD, 1 << TALK | 1 << SKILL)
        self.assertEqual(self.d.ILCT_ClockGoesOn(), 0, 'a skill that freezes the battle still does')
        self.put(HELD, 1 << TALK)
        self.put(TALKS, 0)
        self.d.ILCT_TalkFrame(1)
        self.assertEqual((self.d.ILCT_TalkGoesOn(), self.d.ILCT_ClockGoesOn(), self.d.ILCT_TalkReady(ctypes.byref(answer))), (0, 0, ORIGINAL))

    def test_a_crystal_leaves_the_battle_alone_and_a_scene_does_not(self):
        self.assertEqual(self.d.ILCT_TalkSuspends(), ORIGINAL, 'nobody talks: a scene of the story')
        self.d.ILCT_TalkFrame(1)
        self.put(TALKS, 1)
        self.assertEqual(self.d.ILCT_TalkSuspends(), RESUME, 'in the first frame of the talk')
        self.d.ILCT_TalkFrame(1)
        self.stack, self.state, self.owner = (self.world.image.alloc(n) for n in (STACK, 0x40, 0x40))
        self.assertEqual(self.command(0x0B6, b'fade', 0, in_step=0)[0], ORIGINAL)
        self.assertEqual((self.d.ILCT_TalkGoesOn(), self.stops), (1, []), 'a fade is no scene')
        self.assertEqual(self.command(0x07E, b'camera', 0, in_step=0), (ORIGINAL, 0, b'camera'))
        self.assertEqual((self.d.ILCT_TalkGoesOn(), self.stops), (0, ['hold', 'idle']), 'now everybody stops, the battle as the script asked')
        self.assertEqual(self.d.ILCT_TalkSuspends(), ORIGINAL)
        self.take(CONTROL_OFF)
        self.d.ILCT_TalkFrame(1)
        self.assertEqual(self.words(FOE)['brain'][0] >> CONTROL_OFF & 1, 1)

    def test_a_shop_is_a_page_of_its_talk(self):
        self.world.image.put_global(MODE, b'\3')
        self.put(PAGE_UP, 1)
        self.put(PAGE_ID, 10)
        self.assertEqual(self.tick(), ORIGINAL)
        self.begin()
        self.world.image.put_global(SETS + 0x14, b'\0')
        self.assertEqual((self.tick(), self.mode()), (RESUME, 3))

    def test_the_choice_of_a_leader_stops_nobody(self):
        self.put(PAGE_ID, 3)
        self.put(PAGE_UP, 1)
        self.calls.clear()
        self.d.ILCT_BattleMenusFrame(1)
        self.put(HELD, 1 << 2)   # a frame after the menu
        self.d.ILCT_BattleMenusFrame(0)
        self.assertEqual(self.calls, [], 'alone')
        self.d.ILCT_BattleMenusFrame(1)
        self.assertEqual(self.calls, ['let_go'])
        self.put(HELD, 1 << 2)
        self.d.ILCT_BattleMenusFrame(1)
        self.assertEqual(self.calls, ['let_go'], 'once an opening')


if __name__ == '__main__':
    unittest.main()
