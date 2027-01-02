"""A friend's units walk to where the host's are: the rule over a slow connection, and the game's own code with WK-01 in it."""
from __future__ import annotations

import ctypes
import math
import random
import struct
import unittest

import test_coop_patch_engine as pe
from coop_native_support import native_test, quiet_faulthandler
from coop_online_support import coop_dll
from coop_online_world import World

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

F = ctypes.c_float
RUN, FRAME = 0.10, 1000 / 60


class State(ctypes.Structure):
    _fields_ = [('placed', ctypes.c_bool), ('coming', ctypes.c_bool), ('pace', F)]


class Host(ctypes.Structure):
    _fields_ = [('number', ctypes.c_uint32), ('at', F * 3), ('heading', F), ('facing', F), ('speed', F)]


class Order(ctypes.Structure):
    _fields_ = [('jump', ctypes.c_bool), ('own', ctypes.c_bool), ('at', F * 3), ('heading', F), ('facing', F), ('speed', F)]


def apart(a, b) -> float:
    return math.hypot(a[0] - b[0], a[2] - b[2])


@native_test
class WalkRuleTest(unittest.TestCase):
    def setUp(self):
        self.dll = ctypes.WinDLL(str(coop_dll()))

    def order(self, state, host, here, age: float = 0, rate: int = 1) -> Order:
        out = Order()
        self.dll.ILCT_GoneSince.restype = F
        ahead = F(self.dll.ILCT_GoneSince(ctypes.byref(host), int(age), rate))
        self.dll.ILCT_Walk(ctypes.byref(state), ctypes.byref(host), (F * 3)(*here), ctypes.byref(out), ahead, rate)
        return out

    @staticmethod
    def host(at=(0, 0, 0), heading=0.0, facing=None, speed=0.0) -> Host:
        return Host(1, (F * 3)(*at), heading, heading if facing is None else facing, speed)

    def drive(self, seed: int, delay_ms: float, jitter_ms: float, loss: float, seconds: int = 120, wall: bool = False, rate: int = 1) -> dict:
        """The host's unit runs, turns and stands at will. The friend hears of it late, sometimes not at all, and starts elsewhere."""
        r = random.Random(seed)
        true, turn, speed = [0.0, 0.0, 0.0], 0.0, 0.0
        here, state, heard, road = [40.0, 0.0, 10.0], State(), None, []
        until, jumps, off, still = 0, 0, [], []
        for frame in range(seconds * 60):
            now = frame * FRAME
            if frame >= until:
                until = frame + r.randrange(20, 240)
                speed = r.choice([0, 0, RUN, RUN, RUN / 3])
                turn = r.uniform(-math.pi, math.pi)
            true[0] += rate * speed * math.sin(turn)
            true[2] += rate * speed * math.cos(turn)
            if frame % 3 == 0 and (r.random() >= loss or speed == 0):
                road.append((now + delay_ms + r.uniform(0, jitter_ms), now, self.host(true, turn, speed=speed)))
            while road and road[0][0] <= now:
                _, told, heard = road.pop(0)
            if heard is None:
                continue
            go = self.order(state, heard, here, now - told, rate)
            if go.jump:
                jumps += 1
                here = list(heard.at)
            blocked = wall and 600 <= frame < 1200
            here[0] += 0 if blocked else rate * go.speed * math.sin(go.heading)
            here[2] += 0 if blocked else rate * go.speed * math.cos(go.heading)
            if not blocked:
                off.append(apart(here, true))
            if speed == 0 and frame > until - 5 and now > 3000:
                still.append((apart(here, true), go.speed))
        return {'jumps': jumps, 'mean': sum(off) / len(off), 'worst': max(off[60:]), 'still': still}

    def test_over_a_connection(self):
        for name, delay, jitter, loss, mean, worst in (('at home', 5, 5, 0, 0.15, 1.0), ('usual', 60, 30, 0.02, 0.25, 2.0), ('poor', 150, 80, 0.10, 0.45, 3.5)):
            for seed in range(6):
                with self.subTest(name, seed=seed):
                    out = self.drive(seed, delay, jitter, loss)
                    self.assertEqual(out['jumps'], 1, 'only to its first place')
                    self.assertLess(out['mean'], mean)
                    self.assertLess(out['worst'], worst)
            print(f"\n{name}: mean {out['mean']:.2f} m, worst {out['worst']:.2f} m off")

    def test_with_speed_mode_on(self):
        for name, delay, jitter, loss, mean in (('at home', 5, 5, 0, 0.3), ('usual', 60, 30, 0.02, 0.45), ('poor', 150, 80, 0.10, 1.2)):
            for rate in (2, 4):
                out = self.drive(1, delay, jitter, loss, rate=rate)
                print(f"\n{name} x{rate}: mean {out['mean']:.2f} m, worst {out['worst']:.2f} m off")
                with self.subTest(name, rate=rate):
                    self.assertEqual(out['jumps'], 1)
                    self.assertLess(out['mean'], mean)

    def test_a_friends_game_runs_at_the_hosts_speed(self):
        world = World(self.dll, foes=0)
        self.addCleanup(world.image.close)
        image, follow = world.image, self.dll.ILCT_PaceFollow
        on = lambda: struct.unpack('<I', ctypes.string_at(image.va(0x208E6B4), 4))[0]
        base = ctypes.c_uint64(image.base)
        for va in (0x1FD4A98, 0x208E6B4):
            image.put_global(va, struct.pack('<I', 1))
        self.assertEqual(follow(base, 0, 0), 1, 'the own game keeps its own speed')
        for mode in (2, 0, 1):
            self.assertEqual((follow(base, mode, 1), on()), (mode, int(mode != 0)))
        self.assertEqual((follow(base, 1, 0), on()), (0, 0), 'back home at normal speed')

    def test_who_stands_stands_still(self):
        for seed in range(6):
            out = self.drive(seed, 60, 30, 0.02)
            self.assertTrue(out['still'])
            self.assertLess(max(d for d, _ in out['still']), 0.55)

    def test_behind_a_wall_it_is_put_there(self):
        out = self.drive(3, 60, 30, 0, wall=True)
        self.assertGreater(out['jumps'], 1)
        self.assertLess(out['mean'], 1.2)

    def test_the_first_place_and_a_far_one(self):
        for name, state, host, here, jump in (
                ('first, 1 m', State(), self.host(), (1, 0, 0), True), ('first, there', State(), self.host(), (0.1, 0, 0), False),
                ('stands, 2 m', State(True, False, RUN), self.host(), (2, 0, 0), False), ('stands, 4 m', State(True, False, RUN), self.host(), (4, 0, 0), True),
                ('never ran, 1 m', State(True, False, 0), self.host(), (1, 0, 0), True), ('runs, 5 m', State(True, False, RUN), self.host(speed=RUN), (5, 0, 0), False),
                ('runs, 7 m', State(True, False, RUN), self.host(speed=RUN), (7, 0, 0), True), ('a floor below', State(True, False, RUN), self.host(), (0, -5, 0), True)):
            with self.subTest(name):
                self.assertEqual(self.order(state, host, here).jump, jump)

    def test_it_keeps_its_way_of_looking(self):
        go = self.order(State(True, False, RUN), self.host(heading=0.5, facing=2.5, speed=RUN), (0, 0, 0))
        self.assertAlmostEqual(go.facing, 2.5, 5, 'a step aside in a fight')
        self.assertAlmostEqual(go.heading, 0.5, 5)
        go = self.order(State(True, False, RUN), self.host(heading=0.5, speed=RUN), (1, 0, 0))
        self.assertAlmostEqual(go.facing, go.heading, 6, 'who runs looks ahead')
        go = self.order(State(True, False, RUN), self.host(heading=0.5, facing=2.5), (0.2, 0, 0))
        self.assertEqual((go.speed, round(go.facing, 5)), (0, 2.5))


PUSH, PUT = (0x23A070, 0x23A107), (0x300310, 0x3003E6)
BODY = [(0x26A0D0, 0x26A140), (0x26A060, 0x26A0C1), (0x26B5A0, 0x26B620), (0x26A330, 0x26A36D), (0x26D6F0, 0x26D820), (0x26C090, 0x26C111)]
PLACE = [PUT, (0x26B0C0, 0x26B165)]
WHERE, OBJECT, NAVIGATION, FACE = 0x265020, 0x263F40, 0x392170, 0x26B6A0
STACK_AT, BACK = pe.STACK + 0x80000, pe.SCRATCH + 0x10
RUNS_ALONE = 0x40000


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class PushTest(unittest.TestCase):
    """0x23A070 as the game runs it, on a friend's units that stand in for the host's."""

    def setUp(self):
        self.twin = pe.Twin.get()
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.d = self.twin.dll
        self.addCleanup(self.d.ILCT_MirrorClear)
        self.addCleanup(self.d.ILCT_OnlineWalkOn, 0)
        self.addCleanup(self.d.ILCT_OnlineStand, 0)
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        self.d.ILCT_OnlineWalkAttach(ctypes.c_uint64(pe.TWIN_BASE))
        self.d.ILCT_MirrorClear()
        self.host, self.friend = World(self.d, foes=2, seed=4), World(self.d, foes=0, seed=4)
        for world in (self.host, self.friend):
            self.addCleanup(world.image.close)
        for index in (10, 11):
            u = self.host.units[index]
            self.friend.add(index + 30, foe=u['foe'])
            self.friend.image.p32(self.friend.names[index + 30].root + 0x100, u['copy'])
        for index, actor in self.friend.names.items():
            img = self.friend.image
            img.p8(actor.root + 3, 0x60)
            img.p64(actor.root + 0x30, actor.actor)
            img.p64(actor.phys + 0xF0, actor.phys + 0x800)
        self.now = 1000

    def play(self, index: int, at, on: bool = True, flags: int = 0, stand: bool = False) -> dict:
        """One push of the friend's unit that stands at `at`, after the host's records came in."""
        self.now += 100
        self.friend.set(index, at=at)
        actor = self.friend.names[index]
        self.assertEqual(self.d.ILCT_MirrorHear(ctypes.c_uint64(self.host.image.base), ctypes.c_uint64(self.now)), 1)
        self.assertEqual(self.d.ILCT_MirrorStep(ctypes.c_uint64(self.friend.image.base), (ctypes.c_uint32 * 11)()), 1)
        self.d.ILCT_OnlineWalkOn(int(on))
        self.d.ILCT_OnlineStand(ctypes.c_uint64(actor.actor if stand else 0))
        with quiet_faulthandler():
            emu = pe.Emulator(self.twin)
        uc, heap = emu.uc, self.friend.image.heap
        uc.mem_map(heap, self.friend.image.HEAP)
        uc.mem_write(heap, ctypes.string_at(heap, self.friend.image.HEAP))
        self.assertEqual(struct.unpack('<Q', uc.mem_read(actor.actor, 8))[0] & 1, 1)
        uc.mem_write(actor.actor, struct.pack('<Q', struct.unpack('<Q', uc.mem_read(actor.actor, 8))[0] | flags))
        uc.mem_write(actor.actor + 0x158, struct.pack('<3f', 0, 9, 9))
        uc.mem_write(actor.phys + 0xD0, struct.pack('<f', 0.05))
        uc.mem_write(STACK_AT, struct.pack('<Q', BACK))
        gpr = {n: 0x1100 + 0x11 * k for k, n in enumerate(pe.GPRS)}
        gpr.update(RSP=STACK_AT, RCX=actor.actor)
        seen, facing = [], []

        def callee(_uc, target):
            seen.append(target)
            if target == FACE:
                facing.append(struct.unpack('<f', struct.pack('<Q', uc.reg_read(X.UC_X86_REG_XMM1) & (1 << 64) - 1)[:4])[0])
            if target == WHERE:
                for reg, k in ((X.UC_X86_REG_RDX, 0), (X.UC_X86_REG_R8, 1), (X.UC_X86_REG_R9, 2)):
                    uc.mem_write(uc.reg_read(reg), struct.pack('<f', at[k]))
            uc.reg_write(X.UC_X86_REG_RAX, uc.reg_read(X.UC_X86_REG_RCX) if target == OBJECT else 0)

        ours = [emu.dll, *((p, p + pe.PAGE) for p in emu.buffers), PUSH, *BODY, *PLACE]
        out = emu.run(PUSH[0], lambda x: any(a <= x < b for a, b in ours), {'gpr': gpr, 'xmm': [k * 7 for k in range(16)], 'rflags': 0x202}, on_callee=callee)
        self.assertEqual((out['exit'], out['gpr']['RSP'], out['gpr']['RBX']), (BACK, STACK_AT + 8, gpr['RBX']))

        def floats(where, n):
            old = uc.mem_read(where, 4 * n)
            return struct.unpack(f'<{n}f', bytes(out['final'].get(where + k, old[k]) for k in range(4 * n)))
        return {'heading': floats(actor.phys + 0xA4, 1)[0], 'facing': facing[-1], 'speed': floats(actor.phys + 0xD0, 1)[0],
                'at': floats(actor.actor + 0xD0, 3), 'seen': seen}

    def test_the_body_takes_the_way_to_the_host(self):
        self.host.set(1, at=[0, 0, 0], turn=(RUN, 0.5, 0.5))
        self.play(1, [0, 0, 0])
        out = self.play(1, [1, 0, 0])
        want = math.atan2(math.sin(0.5) - 1, math.cos(0.5))
        self.assertAlmostEqual(out['heading'], want, 4)
        self.assertGreater(out['speed'], 0.09)
        self.assertNotIn(NAVIGATION, out['seen'])

    def test_a_foe_too(self):
        self.host.set(10, at=[5, 1, 5], turn=(RUN, -2.0, 1.0))
        self.play(40, [5, 1, 5])
        out = self.play(40, [5, 1, 5])
        self.assertAlmostEqual(out['heading'], -2.0, 4)
        self.assertAlmostEqual(out['facing'], 1.0, 4)
        self.assertAlmostEqual(out['speed'], RUN, 4)

    def test_a_leader_whose_body_ran_by_itself(self):
        """0x236300 marks such a leader, and the game would leave the old speed in the body."""
        self.host.set(1, at=[0, 0, 0], turn=(0, 0.5, 0.5))
        self.play(1, [0, 0, 0])
        self.assertAlmostEqual(self.play(1, [0, 0, 0], on=False, flags=RUNS_ALONE)['speed'], 0.05, 4)
        self.assertEqual(self.play(1, [0, 0, 0], flags=RUNS_ALONE)['speed'], 0)

    def test_nobodys_leader_stands_whatever_the_pad_says(self):
        self.host.set(1, at=[0, 0, 0], turn=(RUN, 0.5, 0.5))
        out = self.play(1, [0, 0, 0], on=False, flags=RUNS_ALONE, stand=True)
        self.assertEqual((out['speed'], out['at']), (0, (0, 0, 0)))
        self.assertAlmostEqual(out['heading'], 9 - 2 * math.pi, 4)
        self.assertAlmostEqual(out['facing'], 9 - 2 * math.pi, 4, 'as it looked')
        self.assertAlmostEqual(self.play(40, [5, 1, 5], on=False, flags=RUNS_ALONE)['speed'], 0.05, 4, 'nobody stands now')

    def test_too_far_away_it_is_put_there(self):
        self.host.set(10, at=[50, 1, 50], turn=(RUN, 0.25, 0.25))
        out = self.play(40, [5, 1, 5])
        self.assertEqual(out['at'], (50, 1, 50))
        self.assertEqual(out['seen'].count(NAVIGATION), 1)
        self.assertAlmostEqual(out['heading'], 0.25, 4)

    def test_off_it_is_the_game(self):
        self.host.set(10, at=[50, 1, 50], turn=(RUN, 0.25, 0.25))
        out = self.play(40, [5, 1, 5], on=False)
        self.assertEqual((out['at'], out['speed']), ((5, 1, 5), 0))
        self.assertNotIn(NAVIGATION, out['seen'])


if __name__ == '__main__':
    unittest.main()
