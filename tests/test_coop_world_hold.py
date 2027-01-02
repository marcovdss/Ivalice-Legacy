"""The world hold (WH-01..WH-19): a friend's game decides nothing by itself, its orders and walking go on, and released it is the game."""
from __future__ import annotations

import ctypes
import struct
import unittest

import test_coop_patch_engine as pe
from coop_native_support import quiet_faulthandler

try:
    import unicorn
    from unicorn import x86_const as X
except ImportError:
    unicorn = None

STACK_AT, BACK = pe.STACK + 0x80000, pe.SCRATCH + 0x10
ACTOR, RECORD, TARGETS, BODY = pe.SCRATCH + 0x130000, pe.SCRATCH + 0x140000, pe.SCRATCH + 0x150000, pe.SCRATCH + 0x160000
ENTRIES = {'WH-01': (0x305CC0, 0), 'WH-02': (0x30B770, 1), 'WH-03': (0x305640, 0), 'WH-04': (0x25B600, 0), 'WH-05': (0x303830, 0),
           'WH-13': (0x268D10, 0), 'WH-15': (0x314440, 1)}
PRESSED, FOUND, EVENT, AREA_CHANGE = 0x209A2C4, 0x209A2B4, 0x3DBCF0, 0x314440
CALLS = {'WH-06': (0x319340, 0x2FFA60), 'WH-07': (0x304962, 0x30EF20), 'WH-08': (0x305B09, 0x2FFCF0), 'WH-09': (0x2FFC7C, 0x2FFCF0),
         'WH-10': (0x30E884, 0x312280), 'WH-11': (0x234022, 0x2350C0)}
NEXT_ACTION, START_ACTION, DECIDE, RESTING = (0x305AB0, 0x305CB5), 0x30F760, 0x305CC0, 0x377C20
STRIKE, NO_EFFECT, NO_EFFECT_ON, HIT, PAY, OBJECT_OF, KNOWN_ACTION = (0x3191B0, 0x31939C), 0x30B770, 0x30B9B0, 0x307300, 0x305640, 0x263E30, 0x2FFA60
CAN_GO_ON, WAIT = (0x2FFB60, 0x2FFCE0), 0x4021
ORDER, SHORT_ORDER = 0x311B20, (0x311CD0, 0x311CEA)
KEPT = ('RBX', 'RBP', 'RSI', 'RDI', 'R12', 'R13', 'R14', 'R15')


def emu_stats(test, row):
    return test.emu.stats(test.twin.index[row])


class WorldHoldCodeTest(unittest.TestCase):
    def test_boot_prepares_it_and_never_holds(self):
        boot = (pe.COOP / 'src' / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        self.assertEqual((boot.count('online::world_hold_attach(g_host.image_base);'), boot.count('hold_world()')), (1, 0))


@unittest.skipUnless(pe.NATIVE and pe.GAME and unicorn is not None and pe.capstone is not None,
                     'requires the pinned MSYS2 g++, IVALICE_LEGACY_GAME, unicorn and capstone')
class WorldHoldTest(unittest.TestCase):
    def setUp(self):
        self.twin = pe.Twin.get()
        self.twin.reset()
        self.addCleanup(self.twin.reset)
        self.d = self.twin.dll
        self.addCleanup(self.d.ILCT_OnlineReleaseWorld)

    def install(self):
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        self.d.ILCT_OnlineHoldAttach(ctypes.c_uint64(pe.TWIN_BASE))

    def emulator(self, held: bool):
        self.assertEqual((self.d.ILCT_OnlineHoldWorld() if held else self.d.ILCT_OnlineReleaseWorld() and 0, self.d.ILCT_OnlineWorldHeld()),
                         (int(held), int(held)))
        with quiet_faulthandler():
            self.emu = pe.Emulator(self.twin)

    def play(self, start, *inside, answers=None, probe=None, **registers):
        """Runs game code. `answers`: what a callee outside returns in rax."""
        emu, uc = self.emu, self.emu.uc
        ours = [emu.dll, *((p, p + pe.PAGE) for p in emu.buffers), *inside]
        gpr = {n: 0x1100 + 0x11 * k for k, n in enumerate(pe.GPRS)}
        gpr.update(RSP=STACK_AT, **registers)
        uc.mem_write(STACK_AT, struct.pack('<Q', BACK))
        self.given = gpr
        seen = []

        def callee(_uc, at):
            seen.append((at, uc.reg_read(X.UC_X86_REG_R8) & 0xFFFF))
            uc.reg_write(X.UC_X86_REG_RAX, (answers or {}).get(at, 0))

        out = emu.run(start, lambda x: any(a <= x < b for a, b in ours), {'gpr': gpr, 'xmm': [k * 7 for k in range(16)], 'rflags': 0x202},
                      on_callee=callee, probe=probe)
        out['seen'] = seen
        out['changed'] = {a for a in out['final'] if not pe.STACK <= a < pe.STACK + 0x100000 and not emu.dll[0] <= a < emu.dll[1]}
        return out

    def unit(self, flags=0x11, order=None):
        uc = self.emu.uc
        uc.mem_write(ACTOR, bytes(0x1200))
        uc.mem_write(RECORD, bytes(0x400))
        uc.mem_write(ACTOR, struct.pack('<Q', flags | (0x4000 if order else 0)))
        uc.mem_write(ACTOR + 0x698, struct.pack('<Q', RECORD))
        if order:
            uc.mem_write(ACTOR + 0xBA0, struct.pack('<H', order))
            uc.mem_write(ACTOR + 0xBB8, struct.pack('<I', 0x00200013))

    def test_held_functions_return_at_once(self):
        self.install()
        self.emulator(True)
        for row, (at, value) in ENTRIES.items():
            with self.subTest(row):
                out = self.play(at, (at, at + 16), (0x305CB4, 0x305CB5), R8=0)
                self.assertEqual((out['exit'], out['calls'], out['gpr']['RAX'], out['gpr']['RSP']), (BACK, [], value, STACK_AT + 8))
                self.assertEqual({n: out['gpr'][n] for n in KEPT}, {n: self.given[n] for n in KEPT})
                self.assertEqual((out['changed'], out['xmm'][6:]), (set(), [k * 7 for k in range(6, 16)]))

    def test_held_calls_do_not_happen(self):
        self.install()
        self.emulator(True)
        for row, (at, _) in CALLS.items():
            with self.subTest(row):
                out = self.play(at, (at, at + 5))
                self.assertEqual((out['exit'], out['calls'], out['gpr']['RAX'], out['gpr']['RSP']), (at + 5, [], 0, STACK_AT))
                self.assertEqual({n: out['gpr'][n] for n in KEPT}, {n: self.given[n] for n in KEPT})
                self.assertEqual(out['changed'], set())

    def test_a_held_hit_is_noted_for_the_hosts_word_on_it(self):
        self.install()
        self.d.ILCT_OnlineContacts.restype = ctypes.c_uint64
        self.addCleanup(self.d.ILCT_OnlineContacts, 0)
        at = CALLS['WH-06'][0]
        for held, wanted, want in ((True, 1, (1, ACTOR, BODY)), (True, 0, (0, 0, 0)), (False, 1, (0, 0, 0))):
            with self.subTest(held=held, wanted=wanted):
                noted = self.d.ILCT_OnlineContacts(wanted)
                self.emulator(held)
                out = self.play(at, (at, at + 5), probe=lambda uc: struct.unpack('<3Q', uc.mem_read(noted, 24)), RBX=ACTOR, RDX=BODY)
                self.assertEqual((out['exit'], out['probe'], out['calls']), (at + 5, want, [] if held else [CALLS['WH-06'][1]]))

    def test_an_order_of_a_menu_goes_to_the_host(self):
        """Both ways in: the game's own menus, and the short one most menus go through."""
        self.install()
        self.d.ILCT_OnlineOrders.restype = ctypes.c_uint64
        self.addCleanup(self.d.ILCT_OnlineOrders, 2)
        args = {'RCX': 0x10400001, 'RDX': 0x10400002, 'R9': 0}
        for held, answer, want in ((True, 1, 0), (True, 0, 0xFFFFFFFF), (True, 2, 0xFFFFFFFF), (False, 1, None)):
            for start, inside, more, told in ((ORDER, ((ORDER, ORDER + 5), (0x305CB4, 0x305CB5)), {'R8': 3, 'R9': 0x54}, (3, 0x54)),
                                              (SHORT_ORDER[0], (SHORT_ORDER, (ORDER, ORDER + 5), (0x305CB4, 0x305CB5)), {'R8': 0x96}, (0, 0x96))):
                with self.subTest(held=held, answer=answer, start=hex(start)):
                    noted = self.d.ILCT_OnlineOrders(answer)
                    self.emulator(held)
                    out = self.play(start, *inside, probe=lambda uc: struct.unpack('<5I', uc.mem_read(noted, 20)), **{**args, **more})
                    if want is None:
                        self.assertTrue(ORDER + 5 <= out['exit'] < ORDER + 16, 'the game takes it itself')
                        continue
                    self.assertEqual((out['exit'], out['gpr']['RAX'] & 0xFFFFFFFF, out['gpr']['RSP'], out['seen']), (BACK, want, STACK_AT + 8, []))
                    self.assertEqual({n: out['gpr'][n] for n in KEPT}, {n: self.given[n] for n in KEPT})
                    self.assertEqual(out['probe'], (1, 0x10400001, 0x10400002, *told) if answer < 2 else (0,) * 5)

    def test_a_press_goes_to_the_host(self):
        self.install()
        self.d.ILCT_OnlinePresses.restype = ctypes.c_uint64
        for held, found, ready, told, after in ((True, 1, 0x01010101, 1, 0x01010100), (True, -1, 0x01010101, 0, 0x01010101), (True, 3, 0x01000101, 0, 0x01000101),
                                                (True, 3, 0x01010100, 0, 0x01010100), (False, 1, 0x01010101, 0, 0x01010101)):
            with self.subTest(held=held, found=found, ready=hex(ready)):
                noted = self.d.ILCT_OnlinePresses()
                self.emulator(held)
                self.emu.uc.mem_write(FOUND, struct.pack('<i', found))
                self.emu.uc.mem_write(PRESSED, struct.pack('<I', ready))
                out = self.play(0x268D00, (0x268D00, 0x268D16), (0x305CB4, 0x305CB5), probe=lambda uc: struct.unpack('<Q', uc.mem_read(noted, 8))[0])
                self.assertEqual((out['probe'], self.word_after(out, PRESSED)), (told, after))
                self.assertEqual(out['exit'] == BACK, held)

    def test_the_leader_starts_no_scene_and_scripts_go_on(self):
        """Every call of 0x3DBB60 in the exe: those that ask about the leader, and the others. And one straight to the queue."""
        self.install()
        about_the_leader = {0x25B3C3, 0x25BD65, 0x25C4F4, 0x25C5B9, 0x25C669, 0x25C7E7, 0x25D005, 0x25D0B5, 0x25D182, 0x25D2E0, 0x25D39B}
        others = {0x25B72B, 0x266935, 0x266957, 0x2669A6, 0x2669F5, 0x266CD2, 0x268BDB, 0x269700, 0x269766, 0x2699AB, 0x269B71, 0x269C0D}
        for held in (True, False):
            self.emulator(held)
            for call in sorted(about_the_leader | others):
                with self.subTest(held=held, call=hex(call)):
                    out = self.play(call, (call, call + 5), (0x3DBB60, 0x3DBBD8), (EVENT, EVENT + 5), (0x305CB4, 0x305CB5))
                    if held and call in about_the_leader:
                        self.assertEqual((out['exit'], out['gpr']['RAX'], out['gpr']['RSP']), (call + 5, 0, STACK_AT))
                    else:
                        self.assertTrue(EVENT + 5 <= out['exit'] < EVENT + 16, hex(out['exit']))
            out = self.play(EVENT, (EVENT, EVENT + 5), (0x305CB4, 0x305CB5))
            self.assertTrue(EVENT + 5 <= out['exit'] < EVENT + 16, 'what a script asks of another')

    def test_only_the_title_can_be_reached(self):
        self.install()
        for held, location, goes in ((True, 0x200, False), (True, 12, True), (True, 0, True), (False, 0x200, True)):
            with self.subTest(held=held, location=location):
                self.emulator(held)
                out = self.play(AREA_CHANGE, (AREA_CHANGE, AREA_CHANGE + 5), (0x305CB4, 0x305CB5), RCX=location)
                if goes:
                    self.assertTrue(AREA_CHANGE + 5 <= out['exit'] < AREA_CHANGE + 16)
                else:
                    self.assertEqual((out['exit'], out['gpr']['RAX']), (BACK, 1))
        self.addCleanup(self.d.ILCT_OnlineExitsFree, 0)
        self.d.ILCT_OnlineExitsFree(1)
        self.emulator(True)
        out = self.play(AREA_CHANGE, (AREA_CHANGE, AREA_CHANGE + 5), (0x305CB4, 0x305CB5), RCX=0x200)
        self.assertTrue(AREA_CHANGE + 5 <= out['exit'] < AREA_CHANGE + 16, 'an area on the way out')

    def test_released_it_is_the_game(self):
        self.install()
        for before in ('never held', 'held before'):
            if before == 'held before':
                self.emulator(True)
            self.d.ILCT_OnlineReleaseWorld()
            self.emulator(False)
            for row, (at, _) in ENTRIES.items():
                with self.subTest(row, when=before):
                    out = self.play(at, (at, at + 5))
                    self.assertTrue(at + 5 <= out['exit'] < at + 16, hex(out['exit']))
                    self.assertEqual(out['calls'], [])
            for row, (at, callee) in CALLS.items():
                with self.subTest(row, when=before):
                    out = self.play(at, (at, at + 5))
                    self.assertEqual((out['exit'], out['calls'], out['changed']), (at + 5, [callee], set()))

    def test_no_game_over_of_its_own(self):
        """The Game Over asked for on every tick, and the one an open menu turns into. The choice of another member is the game's."""
        self.install()
        screen, behind, game_over, another = 0x35C7B0, 0x27EFA0, 0x0B, 0x18
        for held in (True, False):
            self.emulator(held)
            for at, number, left_out in ((screen, game_over, True), (screen, another, False), (behind, 3, True)):
                with self.subTest(held=held, at=hex(at), screen=number):
                    out = self.play(at, (at, at + 5), (0x305CB4, 0x305CB5), RCX=number, RDX=1)
                    if held and left_out:
                        self.assertEqual((out['exit'], out['gpr']['RSP'], out['calls'], out['changed']), (BACK, STACK_AT + 8, [], set()))
                        self.assertEqual({n: out['gpr'][n] for n in KEPT}, {n: self.given[n] for n in KEPT})
                    else:
                        self.assertTrue(at + 5 <= out['exit'] < at + 16, hex(out['exit']))
                        self.assertEqual(out['changed'], set())

    def test_without_the_game_over_rows_a_friend_still_gets_in(self):
        for row in ('WH-18', 'WH-19'):
            with self.subTest(row):
                self.twin.reset()
                self.twin.poke(pe.TWIN_BASE + self.twin.rows[self.twin.index[row]]['rva'], b'\xE9\x01\x02\x03\x00')
                self.install()
                self.assertEqual((self.d.ILCT_OnlineHoldWorld(), self.d.ILCT_OnlineWorldHeld()), (1, 1))
                self.d.ILCT_OnlineReleaseWorld()

    def test_a_spawner_lets_nobody_in(self):
        """All of 0x2697A0: what its script did before ends either way, only the start of the entry function is left out."""
        self.install()
        self.addCleanup(self.d.ILCT_FoesFree, 0)
        enter, cancel, start, script, slots = (0x2697A0, 0x2697D2), 0x3DB420, 0x269640, BODY, TARGETS
        for what, held, scene, actor, listed, comes in (('held', 1, 0, ACTOR, slots, False), ('a scene waits for it', 1, 1, ACTOR, slots, True),
                                                        ('not a spawner', 1, 0, ACTOR, 0, True), ('no actor', 1, 0, 0, 0, True), ('released', 0, 0, ACTOR, slots, True)):
            with self.subTest(what):
                self.d.ILCT_FoesFree(scene)
                self.emulator(bool(held))
                self.emu.uc.mem_write(script, bytes(0x100))
                self.emu.uc.mem_write(script + 0x30, struct.pack('<Q', actor))
                self.emu.uc.mem_write(ACTOR + 0x40, struct.pack('<Q', listed))
                out = self.play(enter[0], enter, (0x305CB4, 0x305CB5), RCX=script)
                self.assertEqual((out['exit'], out['calls'], out['changed']), (start if comes else BACK, [cancel, cancel], set()))
                self.assertEqual([r8 for _, r8 in out['seen'][:2]], [3, 3])
                self.assertEqual({n: out['gpr'][n] for n in KEPT}, {n: self.given[n] for n in KEPT})

    def test_a_chest_stands_as_the_host_says(self):
        self.install()
        self.addCleanup(self.d.ILCT_OnlineChests, 2)
        at, roll = 0x354454, 0x267CB0
        for held, answer, told in ((True, 0, 0), (True, 1, 1), (True, 2, None), (False, 0, None)):
            with self.subTest(held=held, answer=answer):
                self.d.ILCT_OnlineChests(answer)
                self.emulator(held)
                out = self.play(at, (at, at + 5), answers={roll: 0x77}, RCX=TARGETS, RBP=BODY)
                self.assertEqual((out['exit'], out['calls'], out['gpr']['RAX']), (at + 5, [] if told is not None else [roll], 0x77 if told is None else told))
                self.assertEqual({n: out['gpr'][n] for n in KEPT}, {n: self.given[n] for n in KEPT})
                self.assertEqual((out['changed'], out['gpr']['RSP']), (set(), STACK_AT))

    def test_every_unit_is_looked_at_where_the_game_removes_it(self):
        self.install()
        self.d.ILCT_FoesWatched.restype = ctypes.c_uint64
        at = CALLS['WH-11'][0]
        for held in (True, False):
            noted = self.d.ILCT_FoesWatched()
            self.emulator(held)
            out = self.play(at, (at, at + 5), probe=lambda uc: struct.unpack('<Q', uc.mem_read(noted, 8))[0], RCX=BODY)
            self.assertEqual((out['exit'], out['probe'], out['calls']), (at + 5, BODY if held else 0, [] if held else [CALLS['WH-11'][1]]))

    def test_without_the_spawners_a_friend_still_gets_in(self):
        for broken in (False, True):
            self.twin.reset()
            if broken:
                self.twin.poke(pe.TWIN_BASE + self.twin.rows[self.twin.index['WH-16']]['rva'], b'\xE9\x01\x02\x03\x00')
            self.install()
            self.assertEqual((self.d.ILCT_OnlineHoldWorld(), self.d.ILCT_OnlineWorldHeld(), self.d.ILCT_OnlineFoesHeld()), (1, 1, int(not broken)))
            self.d.ILCT_OnlineReleaseWorld()
            self.assertEqual(self.d.ILCT_OnlineFoesHeld(), 0)

    def test_an_order_starts_and_nothing_is_chosen(self):
        self.install()
        self.emulator(True)
        inside = (NEXT_ACTION, (DECIDE, DECIDE + 16))
        self.unit(order=5)
        out = self.play(NEXT_ACTION[0], *inside, RCX=ACTOR, RDX=0, answers={START_ACTION: 1})
        self.assertEqual((out['exit'], out['seen']), (BACK, [(START_ACTION, 5)]), 'the order that waits is started, without a local check')
        self.unit()
        out = self.play(NEXT_ACTION[0], *inside, RCX=ACTOR, RDX=0, answers={START_ACTION: 1}, probe=emu_stats(self, 'WH-01'))
        self.assertEqual(out['probe'], (2, 0, 2), 'asked for both programs, and nothing came of it')
        self.assertEqual((out['exit'], out['seen'][-1], {at for at, _ in out['seen']}), (BACK, (START_ACTION, WAIT), {START_ACTION, RESTING}))
        self.emulator(False)
        self.unit()
        out = self.play(NEXT_ACTION[0], NEXT_ACTION, (DECIDE, DECIDE + 5), RCX=ACTOR, RDX=0, answers={START_ACTION: 1})
        self.assertTrue(DECIDE < out['exit'] < DECIDE + 16, 'released, the unit is asked')

    def test_a_blow_lands_without_cost_or_harm(self):
        self.install()
        for held, calls in ((True, [OBJECT_OF, NO_EFFECT_ON, KNOWN_ACTION]), (False, [OBJECT_OF, NO_EFFECT_ON, KNOWN_ACTION])):
            self.emulator(held)
            self.unit()
            uc = self.emu.uc
            uc.mem_write(TARGETS, struct.pack('<QI', 0x1234, 0))
            uc.mem_write(0x2EBF138, bytes(8))
            out = self.play(STRIKE[0], STRIKE, (PAY, PAY + (16 if held else 5)), (0x305CB4, 0x305CB5), RCX=ACTOR, RDX=TARGETS, R8=0,
                            answers={OBJECT_OF: BODY, KNOWN_ACTION: 1, NO_EFFECT_ON: 0})
            self.assertEqual(out['calls'], calls, held)
            self.assertTrue(out['exit'] == BACK if held else PAY < out['exit'] < PAY + 16)
            self.assertNotIn(HIT, out['calls'])

    def test_a_running_action_is_not_taken_back(self):
        self.install()
        for held, asked, result in ((True, [], 6), (False, [0x2FFCF0], 6)):
            self.emulator(held)
            self.unit(flags=0)
            uc = self.emu.uc
            uc.mem_write(ACTOR + 0x77C, struct.pack('<I', 1))
            uc.mem_write(ACTOR + 0x714, struct.pack('<H', 7))
            uc.mem_write(0x2089340, bytes(4))
            out = self.play(CAN_GO_ON[0], CAN_GO_ON, RCX=ACTOR, answers={0x31B7E0: BODY, KNOWN_ACTION: 1, 0x2FFCF0: 1})
            self.assertEqual([c for c in out['calls'] if c == 0x2FFCF0], asked)
            (self.assertNotEqual if held else self.assertEqual)(out['gpr']['RAX'], result)

    def test_a_roll_left_out_leaves_no_old_outcome(self):
        self.install()
        self.emulator(True)
        uc = self.emu.uc
        at = ENTRIES['WH-05'][0]
        for count, cleared in ((0, 0), (3, 3), (32, 32), (33, 32), (0x7FFFFFFF, 32), (-1, 0)):
            with self.subTest(count=count):
                old = struct.pack('<Ii', 9, count) + b''.join(struct.pack('<QII', 0x70 + k, 8, 0x55) for k in range(40))
                uc.mem_write(TARGETS, old)
                out = self.play(at, (at, at + 16), (0x305CB4, 0x305CB5), RCX=ACTOR, R8=TARGETS)
                want = struct.pack('<Ii', 9, count) + b''.join(struct.pack('<QII', 0x70 + k, 0 if k < cleared else 8, 0x55) for k in range(40))
                now = bytearray(old)
                for a in out['changed']:
                    now[a - TARGETS] = out['final'][a]
                self.assertEqual(bytes(now), want)

    def test_it_outlives_co_op(self):
        d = self.d
        self.install()
        self.assertEqual(d.ILCT_OnlineHoldWorld(), 1)
        for name, step in (('started', lambda: d.ILCT_PatchSetArmed(1)), ('a mode', lambda: d.ILCT_PatchSetMode(1)),
                           ('settings', lambda: d.ILCT_PatchApplySubsystems(0)), ('a fault', lambda: d.ILCT_PatchFault(0xFFFFFFFF)),
                           ('stopped', lambda: d.ILCT_PatchSetArmed(0))):
            step()
            self.assertEqual(d.ILCT_OnlineWorldHeld(), 1, name)
        d.ILCT_OnlineReleaseWorld()
        d.ILCT_PatchSetArmed(1)
        self.assertEqual(d.ILCT_OnlineWorldHeld(), 0)

    def test_all_or_none(self):
        for row in (*ENTRIES, 'WH-12', 'WH-14', *CALLS):
            with self.subTest(row):
                self.twin.reset()
                self.twin.poke(pe.TWIN_BASE + self.twin.rows[self.twin.index[row]]['rva'], b'\xE9\x01\x02\x03\x00')
                self.install()
                self.assertEqual((self.d.ILCT_OnlineHoldWorld(), self.d.ILCT_OnlineWorldHeld()), (0, 0))
                open_rows = [r for r in (*ENTRIES, *CALLS) if self.d.ILCT_OnlineRowOpen(self.twin.index[r])]
                self.assertEqual(open_rows, [])

    def test_the_status_writer_as_the_mirror_calls_it(self):
        """0x30E360 past the held test: the bit and the time, no reward, and no motion for a fall."""
        self.install()
        self.emulator(True)
        writer, owner, rewards, dismiss, motion = (0x30E360, 0x30E88C), 0x31B860, 0x312280, 0x300FC0, 0x3299B0
        name, recount, get_up = 0x3284D0, 0x30FED0, 0x301140
        cases = [('slow', 5, 1234, 3, (0, 0), (1 << 5, 0), {name}), ('slow, no name', 5, 1234, 3 | 0x10, (0, 0), (1 << 5, 0), set()),
                 ('fall', 0, 0, 3, (0, 0), (1, 0), {name, dismiss}), ('up', 0, 0, 3, (1, 0), (0, 0), {get_up}),
                 ('worn', 20, 0, 3, (0, 0), (0, 1 << 20), {name}), ('taken off', 20, 0, 3, (0, 1 << 20), (0, 0), set())]
        for what, status, ticks, flags, before, after, called in cases:
            with self.subTest(what):
                op = {(True, True): 3, (False, True): 0, (True, False): 4, (False, False): 1}[after > before, before[1] == after[1]]
                self.unit()
                uc = self.emu.uc
                uc.mem_write(RECORD + 5, b'\x01')
                uc.mem_write(RECORD + 0x64, struct.pack('<I', before[0]))
                uc.mem_write(RECORD + 0x3C, struct.pack('<I', before[1]))
                uc.mem_write(STACK_AT + 0x28, struct.pack('<iiIiii', 77, 0, flags, 0, op, 0))
                out = self.play(writer[0], writer, answers={owner: ACTOR, RESTING: 1}, RCX=RECORD, RDX=0, R8=status, R9=ticks)
                self.assertEqual(out['exit'], BACK)
                now = {at: self.word_after(out, RECORD + at) for at in (0x64, 0x3C, 0xBC + 4 * status)}
                self.assertEqual((now[0x64], now[0x3C]), after)
                if op == 3:
                    self.assertEqual(now[0xBC + 4 * status], ticks)
                calls = set(out['calls'])
                self.assertNotIn(rewards, calls)
                self.assertNotIn(NO_EFFECT_ON, calls, 'the held test is not asked')
                self.assertEqual(calls & {name, dismiss, motion, get_up}, called)
                self.assertIn(recount, calls)

    def test_an_order_from_the_host_and_who_waits_for_what(self):
        """The three calls of perform.cpp on the game's own code: give an order, let the brain take it, stop."""
        self.install()
        self.emulator(True)
        give, brain, begin, find = (0x311CF0, 0x311E0B), (0x308709, 0x308751), (0x30F760, 0x30F99A), 0x31B7E0
        uc = self.emu.uc
        self.unit()
        uc.mem_write(STACK_AT + 0x28, struct.pack('<Q', 0))
        out = self.play(give[0], give, RCX=ACTOR, RDX=0x00200013, R8=0, R9=7)
        self.assertEqual((out['exit'], out['gpr']['RAX']), (BACK, 0))
        self.assertEqual((self.word_after(out, ACTOR + 0xBA0) & 0xFFFF, self.word_after(out, ACTOR + 0xBA4) & 0x8000, self.word_after(out, ACTOR + 0xBB8),
                          self.word_after(out, ACTOR) & 0x4000), (7, 0x8000, 0x00200013, 0x4000))
        for what, phase, to_the_end, taken in (('charging, let go', 4, 0, True), ('charging', 4, 0x8000, False), ('striking', 9, 0x8000, False)):
            with self.subTest(what):
                self.unit(order=7)
                uc.mem_write(ACTOR + 0x708, struct.pack('<QIH', ACTOR + 0xBA0, 0x00200012, 5))
                uc.mem_write(ACTOR + 0x6B4, bytes([phase]))
                uc.mem_write(ACTOR + 0xBA4, struct.pack('<H', to_the_end))
                out = self.play(brain[0], brain, NEXT_ACTION, begin, RBX=ACTOR, answers={find: 0})
                self.assertEqual(out['exit'], brain[1])
                self.assertEqual((self.word_after(out, ACTOR + 0x714) & 0xFFFF, self.word_after(out, ACTOR + 0x710)), (7, 0x00200013) if taken else (5, 0x00200012))
                self.assertEqual(self.word_after(out, ACTOR) & 0x4000, 0 if taken else 0x4000)
        self.unit()
        uc.mem_write(ACTOR + 0x714, struct.pack('<H', 5))
        uc.mem_write(STACK_AT + 0x28, struct.pack('<Q', 1))
        out = self.play(begin[0], begin, RCX=ACTOR, RDX=0x1EEC298, R8=WAIT, R9=0)
        self.assertEqual((out['exit'], out['gpr']['RAX'], self.word_after(out, ACTOR + 0x714) & 0xFFFF), (BACK, 1, WAIT))
        self.assertIn(0x3105D0, out['calls'], 'what ran is given up first')
        action, _, kind = struct.unpack('<HHh', uc.mem_read(0x1EEC298, 6))
        self.assertEqual((action, kind >= 0), (WAIT, True), 'the wait command, without the mark of a manual order')

    def test_a_combo_goes_on_with_the_hosts_outcome(self):
        """The brain's end of a stroke, with the outcome show.cpp left in the action: the next stroke starts there, or the action is over."""
        self.install()
        self.emulator(True)
        brain, swing, run, can, flees, begin, no_targets = (0x308751, 0x3087DD), (0x30FA00, 0x30FA92), 0x307BE0, 0x30C010, 0x253B90, 0x30F760, 0x316D30
        uc = self.emu.uc
        for what, outcome, fleeing, goes_on in (('one more', 0x400, 0, True), ('the last', 0, 0, False), ('a critical, the last', 0x800, 0, False), ('the party flees', 0x400, 1, False)):
            with self.subTest(what):
                self.unit()
                uc.mem_write(ACTOR + 0x708, struct.pack('<QIH', ACTOR + 0xBA0, 0x00200013, 0x60))
                uc.mem_write(ACTOR + 0x6B4, bytes([9, 0, 0, 1, 2]))
                uc.mem_write(ACTOR + 0x780, struct.pack('<QI', BODY, outcome))
                uc.mem_write(STACK_AT + 0x28, struct.pack('<Q', BACK))
                out = self.play(brain[0], brain, swing, RBX=ACTOR, answers={run: 2, can: 1, flees: fleeing, begin: 1})
                self.assertEqual(out['exit'], BACK if goes_on else no_targets)
                self.assertEqual(begin in out['calls'], goes_on)
                self.assertEqual(0x3105D0 in out['calls'], not goes_on, 'otherwise the action is given up')
                phase, _, _, count = struct.pack('<I', self.word_after(out, ACTOR + 0x6B4))
                self.assertEqual((phase, count), (5, 2) if goes_on else (9, 1))

    def word_after(self, out, at):
        old = self.emu.uc.mem_read(at, 4)
        return struct.unpack('<I', bytes(out['final'].get(at + k, old[k]) for k in range(4)))[0]

    def test_a_world_that_starts_is_counted(self):
        """0x36FCC0 is reached from two script calls only, so a change of area never gets here."""
        call, party = 0x36FCF2, 0x233C10
        self.assertEqual(self.twin.call('ILCT_PatchInstall').result, pe.OK)
        self.d.ILCT_OnlineStartAttach(ctypes.c_uint64(pe.TWIN_BASE))
        before = self.d.ILCT_OnlineWorldStarts()
        for watching in (0, 1):
            self.d.ILCT_OnlineStartWatch(watching)
            with quiet_faulthandler():
                self.emu = pe.Emulator(self.twin)
            out = self.play(call, (call, call + 5))
            self.assertEqual((out['exit'], out['calls'], out['gpr']['RSP']), (call + 5, [party], STACK_AT), 'the party is still made')
            for at, value in out['final'].items():
                self.emu.uc.mem_write(at, bytes([value]))
            counted = ctypes.cast(self.d.ILCT_OnlineWorldStarts, ctypes.c_void_p).value
            self.assertEqual(self.play(counted)['gpr']['RAX'], before + watching)
        self.d.ILCT_OnlineStartWatch(0)


if __name__ == '__main__':
    unittest.main()
