"""What the host's hits show, shown over a friend's units: words, numbers, flinches and combos, each with the blow it belongs to."""
from __future__ import annotations

import ctypes
import itertools
import struct
import unittest

import test_coop_patch_engine as pe
from coop_native_support import native_test, quiet_faulthandler
from coop_online_support import coop_dll
from coop_online_world import World
from test_coop_hud_battle_log_hits import ctx
from test_coop_online_world import HIT, rec

ATTACK, FIRE, OTHER_ACTION = 0x96, 0x51, 0x97
NO_RESULT, COMBO, CRITICAL = 0xFFFF, 0x400, 0x800
HEALS, MP, OVER_CASTER = 1, 2, 4
WAIT_MS = 300
STRIKE = 5
ME, FOE, FOE2 = 1, 10, 11
U64, U32 = ctypes.c_uint64, ctypes.c_uint32


class HitsCase(unittest.TestCase):
    """Two fake games. The host's hits go through the real hooks, the friend's list says what the game would be asked to show."""

    def setUp(self):
        d = self.dll = ctypes.WinDLL(str(coop_dll()))
        for name, args in (('MirrorHear', [U64, U64]), ('MirrorStep', [U64, ctypes.c_void_p]), ('ShowStep', [U64, U64]), ('ShowBlow', [U64, U64, U64]), ('SetFixedClock', [U64])):
            getattr(d, 'ILCT_' + name).argtypes = args
        d.ILCT_ShowStep.restype = ctypes.c_char_p
        d.ILCT_MirrorClear()
        self.addCleanup(d.ILCT_BlSetHitRows, 0)
        self.addCleanup(d.ILCT_MirrorClear)
        self.addCleanup(d.ILCT_SetFixedClock, 0)
        d.ILCT_HitsListen(1)
        d.ILCT_ShowEffectOf(5)
        self.host, self.friend = World(d, foes=2), World(d, foes=0, seed=3)
        for k in (FOE, FOE2):
            self.friend.add(k, foe=self.host.units[k]['foe'], generation=5)
        for world in (self.host, self.friend):
            self.addCleanup(world.image.close)
        self.now = 5000
        self.assertEqual(self.frame(), [])

    def at(self, world, i) -> int:
        return world.names[i].actor

    def name(self, i) -> str:
        return '%x' % self.friend.units[i]['number']

    def frame(self, ms: int = 16) -> list[str]:
        self.now += ms
        self.dll.ILCT_SetFixedClock(self.now)
        self.assertEqual(self.dll.ILCT_MirrorHear(self.host.image.base, self.now), 1)
        self.assertEqual(self.dll.ILCT_MirrorStep(self.friend.image.base, (U32 * 11)()), 1)
        return self.dll.ILCT_ShowStep(self.friend.image.base, self.now).decode().splitlines()

    def hits(self, caster, target, action=ATTACK, result=0, **numbers):
        self.host.hit(caster, target, action, result, **numbers)

    def blow(self, caster, target):
        self.dll.ILCT_ShowBlow(self.at(self.friend, caster), self.at(self.friend, target), self.now)

    def acts(self, caster, *targets, action=ATTACK, phase=STRIKE):
        img, a = self.friend.image, self.at(self.friend, caster)
        img.p16(a + 0x714, action)
        img.p8(a + 0x6B4, phase)
        img.p32(a + 0x77C, len(targets))
        for k, t in enumerate(targets):
            img.p64(a + 0x780 + 16 * k, self.friend.names[t].root)
            img.p32(a + 0x788 + 16 * k, 0x55500000)

    def word_of(self, caster, k=0) -> int:
        return struct.unpack('<I', ctypes.string_at(self.at(self.friend, caster) + 0x788 + 16 * k, 4))[0]


@native_test
class ShownTest(HitsCase):
    def test_a_hit_is_shown_with_its_blow(self):
        self.hits(ME, FOE, numbers=[(FOE, -123)])
        self.assertEqual(self.frame(), [], 'the friend\'s own swing is still on its way')
        self.blow(ME, FOE2)
        self.blow(FOE, ME)
        self.assertEqual(self.frame(), [], 'somebody else\'s')
        self.blow(ME, FOE)
        me, foe = self.name(ME), self.name(FOE)
        self.assertEqual(self.frame(), [f'effect {me} {foe} 5', f'flinch {me} {foe} 96', f'number {foe} -123 0 0'])
        self.assertEqual(self.frame(), [], 'once')

    def test_a_foe_falls_with_the_blow_that_does_it(self):
        fell = lambda: self.dll.ILCT_MirrorFalls()
        fell()
        self.hits(ME, FOE, numbers=[(FOE, -900)])
        self.host.set(FOE, hp=0, timed=1, left=[0] * 32)
        for _ in range(8):
            self.frame()
        self.assertEqual(fell(), 0, 'its blow has not landed here')
        self.blow(ME, FOE)
        self.frame()
        self.frame()
        self.assertEqual(fell(), 1)
        self.hits(ME, FOE2, numbers=[(FOE2, -900)])
        self.host.set(FOE2, hp=0, timed=1, left=[0] * 32)
        for _ in range(30):
            self.frame()
        self.assertEqual(fell(), 1, 'a blow that never lands does not keep it up')

    def test_a_blow_waits_for_the_host_and_a_hit_not_for_ever(self):
        self.blow(ME, FOE)
        for _ in range(20):
            self.assertEqual(self.frame(), [])
        self.hits(ME, FOE, result=1)
        self.assertEqual(self.frame(), [f'word {self.name(FOE)} 4'], 'the blow was here first')
        self.hits(ME, FOE, result=1)
        self.assertEqual(self.frame(), [], 'a blow counts once')
        self.assertEqual(self.frame(WAIT_MS - 20), [])
        self.assertEqual(self.frame(40), [f'word {self.name(FOE)} 4'], 'no blow came')
        self.blow(ME, FOE)
        self.frame(1000)
        self.hits(ME, FOE, result=1)
        self.assertEqual(self.frame(), [], 'an old blow does not count')

    def test_numbers(self):
        self.hits(ME, FOE, FIRE, late=[(FOE, 40, 1), (FOE, -7, 0, 1), (ME, 33, 1), (ME, 5, 1, 1)])
        self.blow(ME, FOE)
        me, foe = self.name(ME), self.name(FOE)
        self.assertEqual(self.frame()[2:], [f'number {foe} 40 1 0', f'number {foe} -7 0 1', f'number {me} 33 1 0', f'number {me} 5 1 1'])
        self.host.number(FOE2, -9)
        self.assertEqual(self.frame(), [f'number {self.name(FOE2)} -9 0 0'], 'poison: without a hit, at once')
        self.hits(ME, FOE, numbers=[(FOE2, -8), *[(FOE, -k) for k in range(1, 7)]])
        self.blow(ME, FOE)
        self.assertEqual(sorted(self.frame()), sorted([f'effect {me} {foe} 5', f'flinch {me} {foe} 96', f'number {self.name(FOE2)} -8 0 0',
                                                       *[f'number {foe} -{k} 0 0' for k in range(1, 7)]]), 'none is lost')

    def test_the_exp_of_a_fallen_foe_comes_after_the_hit(self):
        me, foe = self.name(ME), self.name(FOE)
        self.host.hit(ME, FOE, ATTACK, numbers=[(FOE, -8)], falls=(120, 3))
        self.assertEqual(self.frame(), [], 'both wait for the blow')
        self.blow(ME, FOE)
        self.assertEqual(self.frame(), [f'effect {me} {foe} 5', f'flinch {me} {foe} 96', f'number {foe} -8 0 0', f'fall {foe} 120 3'])

    def test_many_at_once(self):
        for _ in range(3):
            for k in (FOE, FOE2, 1, 2, 3):
                self.hits(ME, k, FIRE, late=[(k, -1)])
        for _ in range(3):
            for k in (FOE, FOE2, 1, 2, 3):
                self.blow(ME, k)
        self.assertEqual(len(self.frame()), 45)
        for _ in range(300):
            self.hits(ME, FOE, result=1)
        self.assertLessEqual(len(self.frame()), 128)
        self.assertEqual(self.frame(400), [f'word {self.name(FOE)} 4'] * 64, 'a flood is cut, the game goes on')

    def test_what_the_screen_did_not_show_stays_unshown(self):
        self.hits(ME, FOE, result=1)
        self.frame()
        self.hits(ME, FOE, numbers=[(FOE, -5)])
        self.assertEqual(self.dll.ILCT_MirrorHear(self.host.image.base, self.now), 1)
        self.dll.ILCT_ShowSkip()
        self.assertEqual(self.frame(400), [], 'a loading screen in between')
        self.hits(ME, FOE, result=1)
        self.blow(ME, FOE)
        self.assertEqual(self.frame(), [f'word {self.name(FOE)} 4'])

    def test_a_unit_that_is_not_here(self):
        self.friend.remove(FOE)
        self.hits(ME, FOE, numbers=[(FOE, -5), (ME, 6, 1)])
        self.hits(FOE, ME, numbers=[(ME, -4)])
        self.assertEqual(self.frame(), [f'number {self.name(ME)} -4 0 0'], 'nobody swings, the number still counts')

    def test_a_unit_friends_never_heard_of(self):
        self.host.remove(FOE, 'hidden')
        self.frame(200)
        self.hits(ME, FOE, numbers=[(FOE, -5)])
        self.hits(FOE, ME, numbers=[(ME, -4)])
        self.assertEqual(self.frame(), [f'number {self.name(ME)} -4 0 0'])

    def test_the_log_switched_off_changes_nothing(self):
        self.dll.ILCT_BlConfigure(0, 0, 0, 0, 0)
        self.addCleanup(self.dll.ILCT_BlConfigure, 1, 0, 0, 0, 0)
        self.hits(ME, FOE, result=1, numbers=[(FOE, -1)])
        self.blow(ME, FOE)
        self.assertEqual(self.frame(), [f'word {self.name(FOE)} 4', f'number {self.name(FOE)} -1 0 0'])

    def test_nobody_listens_when_nobody_is_there(self):
        self.dll.ILCT_HitsListen(0)
        self.hits(ME, FOE)
        self.dll.ILCT_HitsListen(1)
        self.blow(ME, FOE)
        self.assertEqual(self.frame(400), [])


@native_test
class LineTest(HitsCase):
    """The game's own log lines: 0x46AB10 with whom it is about, the line and its values."""
    def record(self, world, i: int) -> int:
        return world.names[i].battle if i else 0

    def posts(self, line: int, who: int = 0, a: int = 0, b: int = 0, *values: int):
        block = ctypes.create_string_buffer(struct.pack('<QQ7iI', self.record(self.host, a), self.record(self.host, b), *values, *[0] * (7 - len(values)), 1), 0x30)
        self.assertEqual(self.dll.ILCT_BlHandler(ctypes.byref(ctx(rcx=self.record(self.host, who), rdx=line, r8=ctypes.addressof(block))), 1), 0)

    def shown(self) -> list:
        lines = []
        post = ctypes.CFUNCTYPE(None, U64, ctypes.c_uint32, U64)(lambda who, line, at: lines.append((who, line, struct.unpack('<QQ7iI', ctypes.string_at(at, 0x30)))))
        self.assertEqual(self.frame(), [])
        self.dll.ILCT_LinesShow(U64(self.friend.image.base), post)
        return lines

    def test_a_theft_and_a_reward_are_told_once(self):
        self.posts(45, ME, ME, FOE, 0, 0, 0, 0, 0x2005, 2)
        self.posts(38, 0, 0, 0, 120)
        me, foe = self.record(self.friend, ME), self.record(self.friend, FOE)
        self.assertEqual(self.shown(), [(me, 45, (me, foe, 0, 0, 0, 0, 0x2005, 2, 0, 1)), (0, 38, (0, 0, 120, 0, 0, 0, 0, 0, 0, 1))])
        self.assertEqual(self.shown(), [])

    def test_what_a_friends_game_writes_itself_stays_here(self):
        for line in (4, 13, 15, 16, 61, 97):
            self.posts(line, ME, ME, FOE)
        self.assertEqual(self.shown(), [])


@native_test
class ActionTest(HitsCase):
    def test_the_hosts_outcome_goes_into_the_action(self):
        for result in (COMBO, COMBO | CRITICAL | 0x300, 2, 0):
            with self.subTest(hex(result)):
                self.acts(ME, FOE2, FOE)
                self.hits(ME, FOE, result=result)
                self.blow(ME, FOE)
                self.frame()
                self.assertEqual((self.word_of(ME, 0), self.word_of(ME, 1)), (0x55500000, 0x55500000 | result))
        for name, more in (('another action', {'action': OTHER_ACTION}), ('not begun', {'phase': 4})):
            with self.subTest(name):
                self.acts(ME, FOE, **more)
                self.hits(ME, FOE, result=COMBO)
                self.blow(ME, FOE)
                self.frame()
                self.assertEqual(self.word_of(ME), 0x55500000)

    def test_a_dodge_is_known_before_the_blow(self):
        host, a = self.host.image, self.at(self.host, ME)
        for rolled, want in ((3, 3), (7, 7), (8, 0), (0, 0)):
            with self.subTest(rolled):
                host.p32(a + 0x710, self.host.units[FOE]['number'])
                for phase in (0, 4, 5):
                    host.p16(a + 0x714, FIRE)
                    host.p8(a + 0x6B4, phase)
                    host.p32(a + 0x788, rolled if phase == 5 else 0x99)
                    self.friend.image.p32(self.at(self.friend, ME) + 0x710, self.friend.units[FOE]['number'])
                    self.acts(ME, FOE, action=FIRE, phase=4)
                    self.frame()
                self.assertEqual(self.word_of(ME) & 0xFF, 0, 'not before the action has its targets')
                self.acts(ME, FOE, action=FIRE)
                self.frame()
                self.assertEqual(self.word_of(ME), 0x55500000 | want)
                self.friend.image.p32(self.at(self.friend, ME) + 0x788, 0x77)
                self.frame()
                self.assertEqual(self.word_of(ME), 0x77, 'once')
                host.p16(a + 0x714, 0xFFFF)
                self.friend.image.p16(self.at(self.friend, ME) + 0x714, 0xFFFF)
                self.frame()


# The game's own switch, from the outcome to where the hit is worked out.
SWITCH, SWITCH_END = 0x307601, 0x307782
CALLS = {0x30AD90: 'effect_of', 0x2EACD0: 'effect', 0x328480: 'word', 0x312170: 'flinch', 0x329F70: 'gear', 0x28E920: 'strokes', 0x3216E0: 'hate', 0x30B9B0: 'no_effect'}
CASTER, TARGET, CASTER_REC, TARGET_REC, SLOT, ROW = (pe.SCRATCH + 0x130000 + 0x2000 * k for k in range(6))


@native_test
@unittest.skipUnless(pe.GAME and pe.unicorn is not None and pe.capstone is not None, 'requires IVALICE_LEGACY_GAME, unicorn and capstone')
class SameAsTheGameTest(HitsCase):
    def game(self, emu, result, action, effect, weapon, strokes, flag) -> list[str]:
        """What the game itself shows for it."""
        uc, X, out = emu.uc, pe.X, []
        for at, data in ((CASTER + 8, struct.pack('<I', self.friend.units[ME]['number'])), (TARGET + 8, struct.pack('<I', self.friend.units[FOE]['number'])),
                         (TARGET + 0x698, struct.pack('<Q', TARGET_REC)), (TARGET_REC + 0x50, struct.pack('<H', weapon)), (CASTER + 0x6B8, bytes([strokes])),
                         (SLOT + 8, struct.pack('<I', result)), (ROW + 12, struct.pack('<I', flag << 13))):
            uc.mem_write(at, data)

        def called(_uc, at):
            rcx, rdx, r8, r9 = (uc.reg_read(getattr(X, 'UC_X86_REG_' + n)) for n in ('RCX', 'RDX', 'R8', 'R9'))
            name = {CASTER: self.name(ME), TARGET: self.name(FOE)}
            uc.reg_write(X.UC_X86_REG_RAX, effect & 0xFFFFFFFF if CALLS[at] == 'effect_of' else 0)
            low = [v & 0xFFFFFFFF for v in (rcx, rdx, r8, r9)]
            out.extend({'effect': lambda: [f'effect {low[0]:x} {struct.unpack("<I", uc.mem_read(r8, 4))[0]:x} {low[3]:x}'], 'word': lambda: [f'word {name[rcx]} {low[1]}'],
                        'flinch': lambda: [f'flinch {name[rcx]} {name[rdx]} {low[2]:x}'], 'gear': lambda: [f'gear {name[rcx]} {low[1]} {low[2]:x}'],
                        'strokes': lambda: [f'strokes {low[0]:x} {low[1]}']}.get(CALLS[at], list)())

        gpr = {n: 0 for n in pe.GPRS}
        gpr.update(RSP=pe.STACK + 0x80000, RDI=CASTER, RBX=TARGET, R12=1, R13=ROW, R14=SLOT, R15=action)
        ours = [(SWITCH, SWITCH_END), emu.dll, *((p, p + pe.PAGE) for p in emu.buffers)]
        end = emu.run(SWITCH, lambda x: any(a <= x < b for a, b in ours), {'gpr': gpr, 'xmm': [0] * 16, 'rflags': 0x202}, on_callee=called,
                      probe=lambda _: uc.mem_read(CASTER + 0x6B8, 1)[0])
        self.assertEqual(end['exit'], SWITCH_END)
        return out + [f'landed {end["probe"]}']

    def table(self):
        """The friend's action table, below 4 GB as in the game."""
        alloc = ctypes.windll.kernel32.VirtualAlloc
        alloc.restype, alloc.argtypes = ctypes.c_void_p, [ctypes.c_void_p, ctypes.c_size_t, U32, U32]
        rows = next(filter(None, (alloc(at, 0x10000, 0x3000, 4) for at in range(0x20000000, 0x70000000, 0x1000000))))
        head = self.friend.image.alloc(0x20)
        self.friend.image.put(head, struct.pack('<IIHHI', 0, 0x300, 0x40, 0, rows))
        self.friend.image.put_global(0x2EBF138, struct.pack('<Q', head))
        return rows

    def test_every_outcome(self):
        twin = pe.Twin.get()
        twin.reset()
        self.addCleanup(twin.reset)
        self.assertEqual(twin.call('ILCT_PatchInstall').result, pe.OK)
        with quiet_faulthandler():
            emu = pe.Emulator(twin)
        rows, img, me = self.table(), self.friend.image, self.at(self.friend, ME)
        target_rec = struct.unpack('<Q', ctypes.string_at(self.at(self.friend, FOE) + 0x698, 8))[0]
        n = 0
        for outcome, bits, action, effect, weapon, strokes, flag in itertools.product(
                range(13), (0, CRITICAL, 0x700, 0xF00), (ATTACK, OTHER_ACTION), (5, 0, -1), (0x1000, 0x1005), (0, 1, 4), (0, 1)):
            if (outcome not in (2, 4) and weapon != 0x1000) or (outcome not in (7, 9) and flag) or (outcome != 0 and (strokes or effect == 0)):
                continue
            img.p16(target_rec + 0x50, weapon)
            img.p8(me + 0x6B8, strokes)
            ctypes.memmove(rows + action * 0x40 + 12, struct.pack('<I', flag << 13), 4)
            self.dll.ILCT_ShowEffectOf(effect)
            self.hits(ME, FOE, action, outcome | bits)
            self.blow(ME, FOE)
            ours = self.frame() + [f'landed {ctypes.string_at(me + 0x6B8, 1)[0]}']
            self.assertEqual(ours, self.game(emu, outcome | bits, action, effect, weapon, strokes, flag),
                             (outcome, hex(bits), hex(action), effect, hex(weapon), strokes, flag))
            n += 1
        self.assertGreater(n, 200)


if __name__ == '__main__':
    unittest.main()
